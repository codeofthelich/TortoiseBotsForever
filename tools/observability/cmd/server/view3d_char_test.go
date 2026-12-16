package main

import (
	"crypto/sha256"
	"encoding/hex"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"tortoise-observability/internal/scene3d"
)

func TestParseView3DCharURL(t *testing.T) {
	if u, err := parseView3DCharURL("  "); err != nil || u != nil {
		t.Fatalf("empty: %v %v", u, err)
	}
	u, err := parseView3DCharURL("http://127.0.0.1:8081/")
	if err != nil {
		t.Fatal(err)
	}
	if got := u.String(); got != "http://127.0.0.1:8081" {
		t.Errorf("got %q", got)
	}
	u, err = parseView3DCharURL("https://bot:secret@agent.example/base/")
	if err != nil {
		t.Fatal(err)
	}
	if u.Path != "/base" || u.User.Username() != "bot" {
		t.Errorf("got %q", u)
	}
	if strings.Contains(u.Redacted(), "secret") {
		t.Errorf("Redacted leaks the password: %q", u.Redacted())
	}
	for _, bad := range []string{"127.0.0.1:8081", "ftp://host", "http://", "http://host/?x=1", "http://host/#frag"} {
		if u, err := parseView3DCharURL(bad); err == nil || u != nil {
			t.Errorf("%q accepted: %v %v", bad, u, err)
		}
	}
}

func TestView3DCharHandlerForwards(t *testing.T) {
	var gotPath, gotSpec string
	backend := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		gotPath, gotSpec = r.URL.Path, r.URL.Query().Get("spec")
		w.Header().Set("Content-Type", "model/gltf-binary")
		_, _ = w.Write([]byte("glTF-forwarded"))
	}))
	defer backend.Close()
	target, err := url.Parse(backend.URL + "/agent/")
	if err != nil {
		t.Fatal(err)
	}

	rec := serveChar(view3DCharHandler(nil, target), "spec-a")
	if rec.Code != http.StatusOK {
		t.Fatalf("status %d: %s", rec.Code, rec.Body.String())
	}
	if gotPath != "/agent/api/view3d/char" || gotSpec != "spec-a" {
		t.Errorf("backend got path %q spec %q", gotPath, gotSpec)
	}
	if rec.Header().Get("Content-Type") != "model/gltf-binary" || rec.Body.String() != "glTF-forwarded" {
		t.Errorf("answer %q %q", rec.Header().Get("Content-Type"), rec.Body.String())
	}
}

func TestView3DCharHandlerPassesBackendFailure(t *testing.T) {
	backend := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		http.Error(w, `{"error":"no client data"}`, http.StatusServiceUnavailable)
	}))
	defer backend.Close()
	target, _ := url.Parse(backend.URL)

	rec := serveChar(view3DCharHandler(nil, target), "spec-a")
	if rec.Code != http.StatusServiceUnavailable {
		t.Errorf("status %d", rec.Code)
	}
	if !strings.Contains(rec.Body.String(), "no client data") {
		t.Errorf("body %q", rec.Body.String())
	}
}

func TestView3DCharHandlerLocalCache(t *testing.T) {
	if got := serveChar(view3DCharHandler(nil, nil), "spec-a").Code; got != http.StatusNotFound {
		t.Errorf("no folder: status %d", got)
	}

	spec := `{"race":1}`
	root := t.TempDir()
	if err := os.MkdirAll(filepath.Join(root, "chars"), 0o755); err != nil {
		t.Fatal(err)
	}
	sum := sha256.Sum256([]byte(spec))
	file := filepath.Join(root, "chars", hex.EncodeToString(sum[:])+".glb")
	if err := os.WriteFile(file, []byte("glTF-cached"), 0o644); err != nil {
		t.Fatal(err)
	}
	folder, err := scene3d.New(root)
	if err != nil {
		t.Fatal(err)
	}

	rec := serveChar(view3DCharHandler(folder, nil), spec)
	if rec.Code != http.StatusOK || rec.Body.String() != "glTF-cached" {
		t.Errorf("cached: status %d body %q", rec.Code, rec.Body.String())
	}
	if rec.Header().Get("Content-Type") != "model/gltf-binary" {
		t.Errorf("content type %q", rec.Header().Get("Content-Type"))
	}
	if got := serveChar(view3DCharHandler(folder, nil), "another").Code; got != http.StatusNotFound {
		t.Errorf("uncached: status %d", got)
	}
	if got := serveChar(view3DCharHandler(folder, nil), "").Code; got != http.StatusBadRequest {
		t.Errorf("empty spec: status %d", got)
	}
	if got := serveChar(view3DCharHandler(folder, nil), strings.Repeat("x", maxCharSpec+1)).Code; got != http.StatusBadRequest {
		t.Errorf("oversized spec: status %d", got)
	}
}

func serveChar(h http.HandlerFunc, spec string) *httptest.ResponseRecorder {
	req := httptest.NewRequest(http.MethodGet, "/api/view3d/char?spec="+url.QueryEscape(spec), nil)
	rec := httptest.NewRecorder()
	h(rec, req)
	return rec
}

func TestView3DCharHandlerRefusesANonGLBAnswer(t *testing.T) {
	backend := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		_, _ = w.Write([]byte("<html>login</html>"))
	}))
	defer backend.Close()
	target, _ := url.Parse(backend.URL)

	rec := serveChar(view3DCharHandler(nil, target), "spec-a")
	if rec.Code != http.StatusBadGateway {
		t.Errorf("status %d: %s", rec.Code, rec.Body.String())
	}
	if strings.Contains(rec.Body.String(), "login") {
		t.Errorf("the upstream page leaked: %q", rec.Body.String())
	}
}
