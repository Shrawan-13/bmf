package main

import (
	"context"
	"fmt"
	"os"
	"os/exec"
	"strings"
	"time"
)

func adbDevices() ([]string, error) {
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	out, err := exec.CommandContext(ctx, "adb", "devices").Output()
	if err != nil {
		return nil, fmt.Errorf("adb: %w", err)
	}
	var devices []string
	for _, line := range strings.Split(string(out), "\n")[1:] {
		fields := strings.Fields(line)
		if len(fields) >= 2 && fields[len(fields)-1] == "device" {
			devices = append(devices, fields[0])
		}
	}
	return devices, nil
}

func adbRun(args ...string) error {
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	cmd := exec.CommandContext(ctx, "adb", args...)
	out, err := cmd.CombinedOutput()
	if err != nil {
		return fmt.Errorf("%s: %w (%s)", strings.Join(args, " "), err, strings.TrimSpace(string(out)))
	}
	return nil
}

func adbReverse(device string, port int) error {
	return adbRun("-s", device, "reverse",
		fmt.Sprintf("tcp:%d", port), fmt.Sprintf("tcp:%d", port))
}

func adbLaunch(device, pkg, activity string) error {
	return adbRun("-s", device, "shell", "am", "start", "-n", pkg+"/"+activity)
}

func adbBroadcastURL(device, url string) error {
	return adbRun("-s", device, "shell", "am", "broadcast",
		"-a", "bmf.dev.url", "--es", "url", url)
}

func cmdDevices(args []string) int {
	devices, err := adbDevices()
	if err != nil {
		fmt.Fprintf(os.Stderr, "bmf devices: %v\n", err)
		return 1
	}
	if len(devices) == 0 {
		fmt.Println("no connected devices")
		return 0
	}
	for _, d := range devices {
		fmt.Println(d)
	}
	return 0
}
