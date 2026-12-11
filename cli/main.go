// Command bmf is the CLI for the bmf Lua-first app framework: project
// scaffolding plus the development server that hot-reloads Lua/RML/RCSS
// onto a running app over USB (adb reverse), LAN, or a device hotspot.
//
// Protocol spoken by `bmf dev` (consumed by the in-app native DevClient):
//
//	GET /api/manifest?since=<v>&wait=<secs>  long-poll -> "VERSION <n>\nFILE <rel> <sha256> <size>\n..."
//	GET /api/file/<relpath>                 raw bytes
//	GET /api/status                         JSON summary
//	GET /health                             "bmf-dev ok"
package main

import (
	"flag"
	"fmt"
	"os"
)

// parseFlags parses flags anywhere in args (before/after positionals),
// unlike flag.FlagSet.Parse which stops at the first non-flag. Returns the
// positional arguments in order.
func parseFlags(fs *flag.FlagSet, args []string) ([]string, error) {
	var pos []string
	rest := args
	for len(rest) > 0 {
		if err := fs.Parse(rest); err != nil {
			return nil, err
		}
		rem := fs.Args()
		if len(rem) == 0 {
			break
		}
		pos = append(pos, rem[0])
		rest = rem[1:]
	}
	return pos, nil
}

// version is set at release time via -ldflags "-X main.version=<v>".
var version = "dev"

const usage = `bmf — Lua-first app framework CLI

Usage:
  bmf <command> [options]

Commands:
  new NAME [--path DIR] [--id PACKAGE]
		Create a new app project from the embedded template.
  dev [--app DIR] [--port N] [--usb] [--package PKG] [--no-qr] [--host IP]
		Start the dev server (hot reload). --usb uses adb reverse.
  devices				List connected adb devices.
  version				Print the bmf version.

Examples:
  bmf new myapp
  cd myapp && bmf dev --app app --usb
`

func main() {
	os.Exit(run(os.Args[1:]))
}

func run(args []string) int {
	if len(args) == 0 {
		fmt.Print(usage)
		return 2
	}
	switch args[0] {
	case "new":
		return cmdNew(args[1:])
	case "dev":
		return cmdDev(args[1:])
	case "devices":
		return cmdDevices(args[1:])
	case "version", "--version", "-version":
		fmt.Printf("bmf %s\n", version)
		return 0
	case "help", "-h", "--help":
		fmt.Print(usage)
		return 0
	default:
		fmt.Fprintf(os.Stderr, "bmf: unknown command %q\n\n%s", args[0], usage)
		return 2
	}
}
