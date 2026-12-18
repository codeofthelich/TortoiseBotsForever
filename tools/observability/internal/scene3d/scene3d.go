// Package scene3d serves the 3D scene folder `forever-agent scene3d-export`
// writes, read-only, under the dashboard's /api/view3d/assets/ prefix. The
// folder is generated locally from the operator's own game client: it is never
// shipped, uploaded or written by the dashboard.
//
// The layout is the exporter's contract: <out>/<mapId>/index.json, terrain/
// <row>_<col>.glb, placements/<row>_<col>.json or placements/global.json and
// wmo|m2/<fdid>.glb. Every request path is matched against that shape before it
// reaches the filesystem, and the resolved file must stay inside the folder, so
// neither `..` nor a symlink can serve anything else.
package scene3d

import (
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
)

const (
	// AssetsPrefix is the viewer's asset route.
	AssetsPrefix = "/api/view3d/assets/"
	// MaxMapID bounds a map folder name.
	MaxMapID = 9999
	// tileEdge is the client's terrain grid edge; a tile name carries two of
	// these coordinates.
	tileEdge = 63
)

var assetRe = regexp.MustCompile(`^(?:([0-9]{1,4})/(?:` +
	`index\.json` +
	`|placements/(?:global|[0-9]{1,2}_[0-9]{1,2})\.json` +
	`|terrain/[0-9]{1,2}_[0-9]{1,2}\.glb` +
	`|(?:wmo|m2)/[0-9]{1,12}\.glb` +
	`)|chars/[0-9a-f]{64}\.glb)$`)

// Dir is one scene folder. A nil Dir is the feature off: nothing is served.
type Dir struct{ root string }

// New opens the folder. An empty path gives a nil Dir (the viewer still works
// without art); a path that is not a directory is an error. A leading "~/" is
// expanded so the documented default can be typed literally.
func New(root string) (*Dir, error) {
	root = strings.TrimSpace(root)
	if root == "" {
		return nil, nil
	}
	if strings.HasPrefix(root, "~/") {
		if home, err := os.UserHomeDir(); err == nil {
			root = filepath.Join(home, root[2:])
		}
	}
	abs, err := filepath.Abs(root)
	if err != nil {
		return nil, err
	}
	resolved, err := filepath.EvalSymlinks(abs)
	if err != nil {
		return nil, err
	}
	st, err := os.Stat(resolved)
	if err != nil {
		return nil, err
	}
	if !st.IsDir() {
		return nil, &os.PathError{Op: "open", Path: abs, Err: os.ErrInvalid}
	}
	return &Dir{root: resolved}, nil
}

// Root is the folder, empty when the feature is off.
func (d *Dir) Root() string {
	if d == nil {
		return ""
	}
	return d.root
}

// ValidAsset reports whether path is one file of the exporter's layout. It is
// the complete allowlist: no other name is ever joined to the folder.
func ValidAsset(path string) bool {
	m := assetRe.FindStringSubmatch(path)
	if m == nil {
		return false
	}
	if strings.HasPrefix(path, "chars/") {
		return true
	}
	if id, err := strconv.Atoi(m[1]); err != nil || id > MaxMapID {
		return false
	}
	switch {
	case strings.Contains(path, "/terrain/"), strings.Contains(path, "/placements/"):
		base := path[strings.LastIndex(path, "/")+1:]
		if base == "global.json" || base == "index.json" {
			return true
		}
		coords := strings.Split(strings.TrimSuffix(base, filepath.Ext(base)), "_")
		if len(coords) != 2 {
			return false
		}
		for _, c := range coords {
			n, err := strconv.Atoi(c)
			if err != nil || n < 0 || n > tileEdge {
				return false
			}
		}
	}
	return true
}

// path resolves a validated request path to a regular file inside the folder.
// The folder itself is re-resolved on every request: if it was renamed away and
// replaced by a symlink, the served files must not follow it.
func (d *Dir) path(asset string) string {
	if d == nil || !ValidAsset(asset) {
		return ""
	}
	resolvedRoot, err := filepath.EvalSymlinks(d.root)
	if err != nil || resolvedRoot != d.root {
		return ""
	}
	full := filepath.Join(d.root, filepath.FromSlash(asset))
	resolved, err := filepath.EvalSymlinks(full)
	if err != nil {
		return ""
	}
	if resolved != d.root && !strings.HasPrefix(resolved, d.root+string(os.PathSeparator)) {
		return ""
	}
	st, err := os.Stat(resolved)
	if err != nil || !st.Mode().IsRegular() {
		return ""
	}
	return resolved
}

// CharGLB resolves the exported character model for an appearance spec. The
// exporter caches one GLB per spec under chars/<sha256(spec)>.glb; the hash is
// taken over the spec string the viewer sends, or (the other exporter spelling)
// over its base64url-decoded JSON. Either cache name is served; empty when
// neither exists, so the handler can answer 404 and the viewer falls back.
func (d *Dir) CharGLB(spec string) string {
	if d == nil || spec == "" {
		return ""
	}
	if full := d.charFile(spec); full != "" {
		return full
	}
	if raw, err := base64.RawURLEncoding.DecodeString(strings.TrimRight(spec, "=")); err == nil && len(raw) > 0 {
		return d.charFile(string(raw))
	}
	return ""
}

func (d *Dir) charFile(spec string) string {
	sum := sha256.Sum256([]byte(spec))
	return d.path("chars/" + hex.EncodeToString(sum[:]) + ".glb")
}

// Handle serves one asset. GET and HEAD only (the route pattern enforces it);
// a missing folder, an unknown name and a missing file all answer 404, so a
// request cannot probe the disk.
func (d *Dir) Handle(w http.ResponseWriter, r *http.Request) {
	asset := r.PathValue("path")
	full := d.path(asset)
	if full == "" {
		http.NotFound(w, r)
		return
	}
	switch strings.ToLower(filepath.Ext(full)) {
	case ".glb":
		w.Header().Set("Content-Type", "model/gltf-binary")
	case ".json":
		w.Header().Set("Content-Type", "application/json")
	}
	w.Header().Set("Cache-Control", "private, max-age=300")
	http.ServeFile(w, r, full)
}
