package scene3d

import (
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"
)

func TestValidAsset(t *testing.T) {
	good := []string{
		"0/index.json",
		"9999/index.json",
		"70/terrain/0_0.glb",
		"70/terrain/63_63.glb",
		"70/placements/12_3.json",
		"70/placements/global.json",
		"70/wmo/123456.glb",
		"70/m2/1.glb",
	}
	for _, p := range good {
		if !ValidAsset(p) {
			t.Errorf("%q must be served", p)
		}
	}
	bad := []string{
		"",
		"index.json",
		"10000/index.json",
		"70/../index.json",
		"70/%2e%2e/index.json",
		"70/terrain/64_0.glb",
		"70/terrain/0_0.GLB",
		"70/terrain/0_0.gltf",
		"70/placements/1_2_3.json",
		"70/placements/global.json.bak",
		"70/wmo/../../x.glb",
		"70/wmo/1.exe",
		"70/extra/index.json",
		"/70/index.json",
		"70\\index.json",
	}
	for _, p := range bad {
		if ValidAsset(p) {
			t.Errorf("%q must be refused", p)
		}
	}
}

func TestHandleServesOnlyInsideTheFolder(t *testing.T) {
	root := t.TempDir()
	if err := os.MkdirAll(filepath.Join(root, "70", "terrain"), 0o755); err != nil {
		t.Fatal(err)
	}
	file := filepath.Join(root, "70", "terrain", "1_2.glb")
	if err := os.WriteFile(file, []byte("glTF"), 0o644); err != nil {
		t.Fatal(err)
	}
	d, err := New(root)
	if err != nil {
		t.Fatal(err)
	}

	rec := serve(d, "70/terrain/1_2.glb")
	if rec.Code != http.StatusOK {
		t.Fatalf("status %d", rec.Code)
	}
	if got := rec.Header().Get("Content-Type"); got != "model/gltf-binary" {
		t.Errorf("content type %q", got)
	}
	if rec.Body.String() != "glTF" {
		t.Errorf("body %q", rec.Body.String())
	}

	for _, p := range []string{"70/terrain/9_9.glb", "../index.json", "70/../../etc/passwd"} {
		if got := serve(d, p); got.Code != http.StatusNotFound {
			t.Errorf("%q: status %d", p, got.Code)
		}
	}
}

func TestHandleRefusesSymlinkOut(t *testing.T) {
	root := t.TempDir()
	outside := t.TempDir()
	secret := filepath.Join(outside, "index.json")
	if err := os.WriteFile(secret, []byte("secret"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.MkdirAll(filepath.Join(root, "70"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(secret, filepath.Join(root, "70", "index.json")); err != nil {
		t.Skipf("symlinks unavailable: %v", err)
	}
	d, err := New(root)
	if err != nil {
		t.Fatal(err)
	}
	if got := serve(d, "70/index.json"); got.Code != http.StatusNotFound {
		t.Fatalf("symlink out served with status %d", got.Code)
	}
}

func TestNewOffAndBadFolder(t *testing.T) {
	if d, err := New("  "); err != nil || d != nil {
		t.Fatalf("empty path: %v %v", d, err)
	}
	file := filepath.Join(t.TempDir(), "not-a-dir")
	if err := os.WriteFile(file, []byte("x"), 0o644); err != nil {
		t.Fatal(err)
	}
	if _, err := New(file); err == nil {
		t.Fatal("a file must not open as a scene folder")
	}
}

func serve(d *Dir, asset string) *httptest.ResponseRecorder {
	req := httptest.NewRequest(http.MethodGet, AssetsPrefix+asset, nil)
	req.SetPathValue("path", asset)
	rec := httptest.NewRecorder()
	d.Handle(rec, req)
	return rec
}

// The dressed-character cache is one GLB per appearance spec, named by the
// spec's SHA-256. Only that shape is served; a wrong hash is a miss, not a
// path the handler can be steered to.
func TestCharGLB(t *testing.T) {
	if got := (&Dir{}).CharGLB(""); got != "" {
		t.Errorf("empty spec resolved to %q", got)
	}
	off, err := New("")
	if err != nil || off.CharGLB("x") != "" {
		t.Errorf("off folder: %v %v %q", off, err, off.CharGLB("x"))
	}

	root := t.TempDir()
	if err := os.MkdirAll(filepath.Join(root, "chars"), 0o755); err != nil {
		t.Fatal(err)
	}
	spec := `{"race":1,"gender":0,"class":1,"customizations":[],"items":[]}`
	sum := sha256.Sum256([]byte(spec))
	name := hex.EncodeToString(sum[:])
	file := filepath.Join(root, "chars", name+".glb")
	if err := os.WriteFile(file, []byte("glTF"), 0o644); err != nil {
		t.Fatal(err)
	}
	d, err := New(root)
	if err != nil {
		t.Fatal(err)
	}
	if got := d.CharGLB(spec); got != file {
		t.Fatalf("CharGLB = %q, want %q", got, file)
	}
	if got := d.CharGLB("another spec"); got != "" {
		t.Errorf("uncached spec resolved to %q", got)
	}

	// The other exporter spelling hashes the decoded JSON; a base64url spec
	// (what the viewer sends) finds that file too.
	decoded := `{"race":2,"gender":1,"class":3}`
	sum = sha256.Sum256([]byte(decoded))
	decodedName := hex.EncodeToString(sum[:])
	decodedFile := filepath.Join(root, "chars", decodedName+".glb")
	if err := os.WriteFile(decodedFile, []byte("glTF"), 0o644); err != nil {
		t.Fatal(err)
	}
	if got := d.CharGLB(base64.RawURLEncoding.EncodeToString([]byte(decoded))); got != decodedFile {
		t.Errorf("decoded-spec cache = %q, want %q", got, decodedFile)
	}
	if !ValidAsset("chars/" + name + ".glb") {
		t.Error("the exporter's chars/ cache name must be an allowed asset")
	}
	for _, bad := range []string{"chars/" + name + ".GLB", "chars/" + name + ".gltf", "chars/../" + name + ".glb", "chars/abc.glb"} {
		if ValidAsset(bad) {
			t.Errorf("%q must not be served", bad)
		}
	}
}
