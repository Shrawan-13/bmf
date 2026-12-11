package main

import (
	"context"
	"flag"
	"fmt"
	"net"
	"net/http"
	"os"
	"os/signal"
	"path/filepath"
	"strings"
	"syscall"
	"time"
)

// lanIP returns the preferred outbound IPv4 address. This also works when the
// phone gives this machine a hotspot: traffic to 8.8.8.8 leaves via it.
func lanIP() string {
	conn, err := net.Dial("udp", "8.8.8.8:80")
	if err == nil {
		defer conn.Close()
		return conn.LocalAddr().(*net.UDPAddr).IP.String()
	}
	addrs, err := net.InterfaceAddrs()
	if err == nil {
		for _, a := range addrs {
			if ipnet, ok := a.(*net.IPNet); ok && !ipnet.IP.IsLoopback() && ipnet.IP.To4() != nil {
				return ipnet.IP.String()
			}
		}
	}
	return "127.0.0.1"
}

func cmdDev(args []string) int {
	cwd, _ := os.Getwd()
	cfg := loadProjectConfig(cwd)

	flags := flag.NewFlagSet("dev", flag.ContinueOnError)
	appFlag := flags.String("app", "app", "app source directory to serve")
	portFlag := flags.Int("port", 0, "server port (default: bmf.toml dev.port or 8787)")
	usbFlag := flags.Bool("usb", false, "use adb reverse (USB debugging)")
	pkgFlag := flags.String("package", "", "app package to launch before broadcasting the dev URL (USB mode; default: bmf.toml app.id)")
	activityFlag := flags.String("activity", "", "activity class to launch (default: <package>.BmfActivity)")
	hostFlag := flags.String("host", "", "host/IP advertised in the dev URL (default: LAN IP, or 127.0.0.1 with --usb)")
	noQRFlag := flags.Bool("no-qr", false, "do not print a QR code")
	pos, err := parseFlags(flags, args)
	if err != nil {
		return 2
	}
	if len(pos) != 0 {
		fmt.Fprintf(os.Stderr, "bmf dev: unexpected argument %q (usage: bmf dev [--app DIR] [--usb] ...)\n", pos[0])
		return 2
	}

	app, err := filepath.Abs(*appFlag)
	if err != nil {
		fmt.Fprintf(os.Stderr, "bmf dev: %v\n", err)
		return 1
	}
	if info, err := os.Stat(app); err != nil || !info.IsDir() {
		fmt.Fprintf(os.Stderr, "bmf dev: %s does not exist (use --app DIR, e.g. --app app inside a project)\n", app)
		return 1
	}

	port := *portFlag
	if port == 0 {
		port = cfg.DevPort
	}
	if port == 0 {
		port = 8787
	}

	host := *hostFlag
	if host == "" {
		if *usbFlag {
			host = "127.0.0.1"
		} else {
			host = lanIP()
		}
	}
	url := fmt.Sprintf("http://%s:%d/", host, port)
	if cfg.DevURL != "" && *hostFlag == "" && !*usbFlag {
		url = cfg.DevURL
		if !strings.HasSuffix(url, "/") {
			url += "/"
		}
	}

	state, err := newDevState(app)
	if err != nil {
		fmt.Fprintf(os.Stderr, "bmf dev: %v\n", err)
		return 1
	}

	pkg := *pkgFlag
	if pkg == "" {
		pkg = cfg.AppID
	}

	if *usbFlag {
		setupUSB(port, pkg, *activityFlag, url)
	}

	fmt.Printf("bmf dev server serving %s\n", app)
	fmt.Printf("  URL: %s\n", url)
	fmt.Println("  In the app launcher: Connect USB (or scan the QR).")
	fmt.Print("  Shake the phone for debug options. Press Ctrl+C to stop.\n\n")
	if !*noQRFlag {
		printQR(url)
	}

	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	go state.watch(ctx)

	server := &http.Server{
		Addr:    fmt.Sprintf("0.0.0.0:%d", port),
		Handler: &devServer{state: state},
	}
	errCh := make(chan error, 1)
	go func() { errCh <- server.ListenAndServe() }()

	select {
	case <-ctx.Done():
		fmt.Println("\nstopping dev server")
		shutdownCtx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
		defer cancel()
		_ = server.Shutdown(shutdownCtx)
		return 0
	case err := <-errCh:
		if err != nil && err != http.ErrServerClosed {
			fmt.Fprintf(os.Stderr, "bmf dev: %v\n", err)
			return 1
		}
		return 0
	}
}

func setupUSB(port int, pkg, activity, url string) {
	devices, err := adbDevices()
	if err != nil {
		fmt.Fprintf(os.Stderr, "warning: %v (continuing without USB)\n", err)
		return
	}
	if len(devices) == 0 {
		fmt.Fprintln(os.Stderr, "warning: no adb device found for USB reverse")
		return
	}
	for _, device := range devices {
		if err := adbReverse(device, port); err != nil {
			fmt.Fprintf(os.Stderr, "warning: adb reverse failed (%s): %v\n", device, err)
			continue
		}
		fmt.Printf("USB reverse ok (%s): tcp:%d -> device\n", device, port)
		if pkg != "" {
			act := activity
			if act == "" {
				act = pkg + ".BmfActivity"
			}
			_ = adbLaunch(device, pkg, act)
			time.Sleep(500 * time.Millisecond)
		}
		// Delivered live if the app is running; the launcher's URL field
		// (seeded from the last connect) covers the cold-start case.
		if err := adbBroadcastURL(device, url); err == nil {
			fmt.Printf("  dev URL sent to %s: %s\n", device, url)
		}
	}
}
