package main

import (
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"
)

func writeTestApp(t *testing.T) string {
	t.Helper()
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "app.lua"), []byte("print('hi')\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.MkdirAll(filepath.Join(dir, "sub"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "sub", "ui.rml"), []byte("<rml/>\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	return dir
}

func testServer(t *testing.T, dir string) *httptest.Server {
	t.Helper()
	state, err := newDevState(dir)
	if err != nil {
		t.Fatal(err)
	}
	return httptest.NewServer(&devServer{state: state})
}

func get(t *testing.T, url string) (int, string) {
	t.Helper()
	resp, err := http.Get(url)
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	body, err := io.ReadAll(resp.Body)
	if err != nil {
		t.Fatal(err)
	}
	return resp.StatusCode, string(body)
}

func TestManifestFileAndStatus(t *testing.T) {
	dir := writeTestApp(t)
	srv := testServer(t, dir)
	defer srv.Close()

	if code, body := get(t, srv.URL+"/health"); code != 200 || body != "bmf-dev ok\n" {
		t.Fatalf("health: %d %q", code, body)
	}

	code, body := get(t, srv.URL+"/api/manifest")
	if code != 200 {
		t.Fatalf("manifest code %d", code)
	}
	sum := sha256.Sum256([]byte("print('hi')\n"))
	wantHash := hex.EncodeToString(sum[:])
	if !strings.Contains(body, "FILE app.lua "+wantHash+" ") {
		t.Fatalf("manifest missing hashed app.lua:\n%s", body)
	}
	if !strings.Contains(body, "FILE sub/ui.rml ") {
		t.Fatalf("manifest missing nested file:\n%s", body)
	}

	code, body = get(t, srv.URL+"/api/file/app.lua")
	if code != 200 || body != "print('hi')\n" {
		t.Fatalf("file: %d %q", code, body)
	}

	code, body = get(t, srv.URL+"/api/status")
	if code != 200 {
		t.Fatalf("status code %d", code)
	}
	var status struct {
		Version int      `json:"version"`
		Files   int      `json:"files"`
		Paths   []string `json:"paths"`
	}
	if err := json.Unmarshal([]byte(body), &status); err != nil {
		t.Fatal(err)
	}
	if status.Files != 2 || len(status.Paths) != 2 {
		t.Fatalf("unexpected status: %+v", status)
	}
}

func TestPathTraversalRejected(t *testing.T) {
	dir := writeTestApp(t)
	srv := testServer(t, dir)
	defer srv.Close()

	if code, _ := get(t, srv.URL+"/api/file/../main_test.go"); code != 404 {
		t.Fatalf("traversal: got %d, want 404", code)
	}
	if code, _ := get(t, srv.URL+"/api/file/missing.lua"); code != 404 {
		t.Fatalf("missing: got %d, want 404", code)
	}
	if code, _ := get(t, srv.URL+"/nope"); code != 404 {
		t.Fatalf("unknown path: got %d, want 404", code)
	}
}

func manifestVersion(t *testing.T, base string) int {
	t.Helper()
	_, body := get(t, base+"/api/manifest")
	return versionOf(t, body)
}

func versionOf(t *testing.T, body string) int {
	t.Helper()
	line, _, _ := strings.Cut(body, "\n")
	var n int
	if _, err := fmt.Sscanf(line, "VERSION %d", &n); err != nil {
		t.Fatalf("parse manifest %q: %v", body, err)
	}
	return n
}

func TestLongPollTimeoutAndWake(t *testing.T) {
	dir := writeTestApp(t)
	state, err := newDevState(dir)
	if err != nil {
		t.Fatal(err)
	}
	srv := httptest.NewServer(&devServer{state: state})
	defer srv.Close()

	ver := manifestVersion(t, srv.URL)

	// Timeout: returns same version after roughly the wait.
	start := time.Now()
	_, body := get(t, srv.URL+"/api/manifest?since="+strconv.Itoa(ver)+"&wait=0")
	_ = body
	longStart := time.Now()
	_, timedBody := get(t, srv.URL+"/api/manifest?since="+strconv.Itoa(ver)+"&wait=0.3")
	if elapsed := time.Since(longStart); elapsed < 200*time.Millisecond {
		t.Fatalf("long-poll returned too fast: %v", elapsed)
	}
	_ = start
	n := versionOf(t, timedBody)
	if n != ver {
		t.Fatalf("timeout version = %d, want %d", n, ver)
	}

	// Wake: a rescan with changed content answers promptly.
	type result struct {
		body string
		when time.Time
	}
	resCh := make(chan result, 1)
	go func() {
		_, body := get(t, srv.URL+"/api/manifest?since="+strconv.Itoa(ver)+"&wait=10")
		resCh <- result{body, time.Now()}
	}()
	time.Sleep(200 * time.Millisecond)
	changeAt := time.Now()
	if err := os.WriteFile(filepath.Join(dir, "app.lua"), []byte("print('changed')\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	state.rescan()
	select {
	case res := <-resCh:
		if delay := res.when.Sub(changeAt); delay > 2*time.Second {
			t.Fatalf("long-poll woke too late: %v", delay)
		}
		nv := versionOf(t, res.body)
		if nv != ver+1 {
			t.Fatalf("wake version = %d, want %d (body %q)", nv, ver+1, res.body)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("long-poll did not wake")
	}
}

func TestNewScaffoldsProject(t *testing.T) {
	target := filepath.Join(t.TempDir(), "my-cool-app")
	if code := run([]string{"new", "my-cool-app", "--path", target}); code != 0 {
		t.Fatalf("bmf new exit %d", code)
	}
	for _, rel := range []string{
		"bmf.toml", "app/main.lua", "app/ui.rml", "app/ui.rcss",
		"native/kotlin/Example.kt", "README.md", ".gitignore",
	} {
		if _, err := os.Stat(filepath.Join(target, rel)); err != nil {
			t.Fatalf("missing %s: %v", rel, err)
		}
	}
	toml, err := os.ReadFile(filepath.Join(target, "bmf.toml"))
	if err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(string(toml), `name = "my-cool-app"`) ||
		!strings.Contains(string(toml), `id = "com.example.my_cool_app"`) {
		t.Fatalf("bmf.toml not substituted:\n%s", toml)
	}
	err = filepath.WalkDir(target, func(p string, d os.DirEntry, err error) error {
		if err != nil || d.IsDir() {
			return nil
		}
		data, err := os.ReadFile(p)
		if err != nil {
			return err
		}
		if strings.Contains(string(data), "__APP_") {
			t.Errorf("placeholder left in %s", p)
		}
		return nil
	})
	if err != nil {
		t.Fatal(err)
	}

	if code := run([]string{"new", "9bad", "--path", filepath.Join(t.TempDir(), "x")}); code != 1 {
		t.Fatalf("invalid name exit = %d, want 1", code)
	}
	if code := run([]string{"new", "again", "--path", target}); code != 1 {
		t.Fatalf("non-empty target exit = %d, want 1", code)
	}
}
