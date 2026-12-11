package main

import (
	"bytes"
	"embed"
	"flag"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"regexp"
	"strings"
)

//go:embed all:template
var templateFS embed.FS

var (
	appNameRe = regexp.MustCompile(`^[a-zA-Z][a-zA-Z0-9_-]*$`)
	appIDRe   = regexp.MustCompile(`^[a-z][a-z0-9_]*(\.[a-z][a-z0-9_]*)+$`)
)

func sanitizeIDSegment(name string) string {
	name = strings.ToLower(name)
	name = strings.ReplaceAll(name, "-", "_")
	return name
}

func cmdNew(args []string) int {
	flags := flag.NewFlagSet("new", flag.ContinueOnError)
	pathFlag := flags.String("path", "", "destination directory (default: ./NAME)")
	idFlag := flags.String("id", "", "app package id (default: com.example.NAME)")
	pos, err := parseFlags(flags, args)
	if err != nil {
		return 2
	}
	if len(pos) != 1 {
		fmt.Fprintln(os.Stderr, "usage: bmf new NAME [--path DIR] [--id PACKAGE]")
		return 2
	}
	name := pos[0]
	if !appNameRe.MatchString(name) {
		fmt.Fprintf(os.Stderr, "bmf new: invalid app name %q (letters, digits, '-' and '_', starting with a letter)\n", name)
		return 1
	}
	appID := *idFlag
	if appID == "" {
		appID = "com.example." + sanitizeIDSegment(name)
	}
	if !appIDRe.MatchString(appID) {
		fmt.Fprintf(os.Stderr, "bmf new: invalid app id %q (expected dotted segments like com.example.myapp)\n", appID)
		return 1
	}

	target := *pathFlag
	if target == "" {
		abs, err := filepath.Abs(name)
		if err != nil {
			fmt.Fprintf(os.Stderr, "bmf new: %v\n", err)
			return 1
		}
		target = abs
	} else {
		abs, err := filepath.Abs(target)
		if err != nil {
			fmt.Fprintf(os.Stderr, "bmf new: %v\n", err)
			return 1
		}
		target = abs
	}
	if entries, err := os.ReadDir(target); err == nil && len(entries) > 0 {
		fmt.Fprintf(os.Stderr, "bmf new: %s is not empty\n", target)
		return 1
	}

	replacer := func(data []byte) []byte {
		data = bytes.ReplaceAll(data, []byte("__APP_NAME__"), []byte(name))
		data = bytes.ReplaceAll(data, []byte("__APP_ID__"), []byte(appID))
		return data
	}
	err = fs.WalkDir(templateFS, "template", func(p string, d fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		rel, err := filepath.Rel("template", p)
		if err != nil {
			return err
		}
		if rel == "." {
			return os.MkdirAll(target, 0o755)
		}
		dest := filepath.Join(target, rel)
		if d.IsDir() {
			return os.MkdirAll(dest, 0o755)
		}
		data, err := templateFS.ReadFile(p)
		if err != nil {
			return err
		}
		if err := os.MkdirAll(filepath.Dir(dest), 0o755); err != nil {
			return err
		}
		return os.WriteFile(dest, replacer(data), 0o644)
	})
	if err != nil {
		fmt.Fprintf(os.Stderr, "bmf new: %v\n", err)
		return 1
	}

	fmt.Printf("Created %s\n", target)
	fmt.Printf("  app id: %s\n\n", appID)
	fmt.Println("Next:")
	fmt.Printf("  cd %s\n", target)
	fmt.Println("  bmf dev --app app --usb")
	fmt.Println("\nThen in the app: Connect USB (or scan the QR). Shake the phone for debug options.")
	return 0
}
