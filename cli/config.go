package main

import (
	"os"
	"strconv"
	"strings"
)

// projectConfig is the subset of bmf.toml the CLI reads. Parsed with a tiny
// line scanner (sections [app]/[dev], key = "value") so the CLI needs no
// TOML dependency for three values.
type projectConfig struct {
	AppID   string
	DevPort int
	DevURL  string
}

func loadProjectConfig(dir string) projectConfig {
	var cfg projectConfig
	data, err := os.ReadFile(dir + "/bmf.toml")
	if err != nil {
		return cfg
	}
	section := ""
	for _, raw := range strings.Split(string(data), "\n") {
		line := strings.TrimSpace(raw)
		if i := strings.Index(line, "#"); i >= 0 {
			line = strings.TrimSpace(line[:i])
		}
		if line == "" {
			continue
		}
		if strings.HasPrefix(line, "[") && strings.HasSuffix(line, "]") {
			section = strings.TrimSpace(line[1 : len(line)-1])
			continue
		}
		key, value, ok := strings.Cut(line, "=")
		if !ok {
			continue
		}
		key = strings.TrimSpace(key)
		value = strings.Trim(strings.TrimSpace(value), `"'`)
		switch section + "." + key {
		case "app.id":
			cfg.AppID = value
		case "dev.port":
			if n, err := strconv.Atoi(value); err == nil {
				cfg.DevPort = n
			}
		case "dev.url":
			cfg.DevURL = value
		}
	}
	return cfg
}
