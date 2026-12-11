package main

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io/fs"
	"net/http"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
)

// devState tracks the served tree: a version counter bumped on any change,
// plus path -> sha256 for every file. Long-poll waiters block on the changed
// channel, which is closed and recreated on every bump.
type devState struct {
	root string // absolute

	mu      sync.Mutex
	changed chan struct{}
	version int
	files   map[string]string
}

func newDevState(root string) (*devState, error) {
	abs, err := filepath.Abs(root)
	if err != nil {
		return nil, err
	}
	s := &devState{
		root:    abs,
		changed: make(chan struct{}),
		version: 1,
		files:   map[string]string{},
	}
	s.rescan()
	return s, nil
}

func (s *devState) rescan() bool {
	found := map[string]string{}
	_ = filepath.WalkDir(s.root, func(p string, d fs.DirEntry, err error) error {
		if err != nil || d.IsDir() {
			return nil
		}
		rel, err := filepath.Rel(s.root, p)
		if err != nil {
			return nil
		}
		rel = filepath.ToSlash(rel)
		if strings.HasPrefix(rel, ".") || strings.Contains(rel, "/.") {
			return nil
		}
		data, err := os.ReadFile(p)
		if err != nil {
			return nil
		}
		sum := sha256.Sum256(data)
		found[rel] = hex.EncodeToString(sum[:])
		return nil
	})

	s.mu.Lock()
	defer s.mu.Unlock()
	if equalStringMap(found, s.files) {
		return false
	}
	s.files = found
	s.version++
	close(s.changed)
	s.changed = make(chan struct{})
	return true
}

func equalStringMap(a, b map[string]string) bool {
	if len(a) != len(b) {
		return false
	}
	for k, v := range a {
		if b[k] != v {
			return false
		}
	}
	return true
}

func (s *devState) Version() int {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.version
}

// manifest returns the protocol body, optionally long-polling: when
// since == current version and wait > 0 it blocks until the version changes
// or wait elapses.
func (s *devState) manifest(since int, wait time.Duration) string {
	for {
		s.mu.Lock()
		version := s.version
		changed := s.changed
		files := make(map[string]string, len(s.files))
		for k, v := range s.files {
			files[k] = v
		}
		s.mu.Unlock()

		if wait <= 0 || since == 0 || since != version {
			return formatManifest(version, files, s.root)
		}
		select {
		case <-changed:
			// loop and re-read under lock
		case <-time.After(wait):
			return formatManifest(version, files, s.root)
		}
	}
}

func formatManifest(version int, files map[string]string, root string) string {
	var b strings.Builder
	fmt.Fprintf(&b, "VERSION %d\n", version)
	rels := make([]string, 0, len(files))
	for rel := range files {
		rels = append(rels, rel)
	}
	sort.Strings(rels)
	for _, rel := range rels {
		size := int64(0)
		if info, err := os.Stat(filepath.Join(root, filepath.FromSlash(rel))); err == nil {
			size = info.Size()
		}
		fmt.Fprintf(&b, "FILE %s %s %d\n", rel, files[rel], size)
	}
	return b.String()
}

func (s *devState) statusJSON() []byte {
	s.mu.Lock()
	defer s.mu.Unlock()
	paths := make([]string, 0, len(s.files))
	for rel := range s.files {
		paths = append(paths, rel)
	}
	sort.Strings(paths)
	out, _ := json.Marshal(map[string]any{
		"version": s.version,
		"files":   len(s.files),
		"paths":   paths,
	})
	return out
}

func (s *devState) fileBytes(rel string) ([]byte, bool) {
	clean := filepath.Join(s.root, filepath.FromSlash(rel))
	relToRoot, err := filepath.Rel(s.root, clean)
	if err != nil || strings.HasPrefix(relToRoot, "..") {
		return nil, false
	}
	data, err := os.ReadFile(clean)
	if err != nil {
		return nil, false
	}
	return data, true
}

// watch rescans the tree every 500ms until ctx is done.
func (s *devState) watch(ctx context.Context) {
	ticker := time.NewTicker(500 * time.Millisecond)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			if s.rescan() {
				fmt.Printf("  hot reload -> version %d\n", s.Version())
			}
		}
	}
}

type devServer struct {
	state *devState
}

func send(w http.ResponseWriter, body []byte, contentType string) {
	w.Header().Set("Content-Type", contentType)
	w.Header().Set("Content-Length", strconv.Itoa(len(body)))
	w.Header().Set("Cache-Control", "no-store")
	w.WriteHeader(http.StatusOK)
	_, _ = w.Write(body)
}

func (d *devServer) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	fmt.Printf("  %s %s\n", r.Method, r.URL.RequestURI())
	path := r.URL.Path
	switch {
	case path == "/health":
		send(w, []byte("bmf-dev ok\n"), "text/plain")
	case path == "/api/status":
		send(w, d.state.statusJSON(), "application/json")
	case path == "/api/manifest":
		q := r.URL.Query()
		since, _ := strconv.Atoi(q.Get("since"))
		waitSecs, _ := strconv.ParseFloat(q.Get("wait"), 64)
		if waitSecs < 0 {
			waitSecs = 0
		}
		if waitSecs > 30 {
			waitSecs = 30
		}
		send(w, []byte(d.state.manifest(since, time.Duration(waitSecs*float64(time.Second)))), "text/plain")
	case strings.HasPrefix(path, "/api/file/"):
		rel := strings.TrimPrefix(path, "/api/file/")
		data, ok := d.state.fileBytes(rel)
		if !ok {
			http.NotFound(w, r)
			return
		}
		send(w, data, "application/octet-stream")
	default:
		http.NotFound(w, r)
	}
}
