package main

import (
	"errors"
	"io"
	"log"
	"net/http"
	"net/url"
	"strings"
	"time"

	"tortoise-observability/internal/scene3d"
)

// maxCharSpec bounds the viewer's appearance spec. The largest real spec (a
// race's choices plus a full outfit) is a few hundred bytes; the cap keeps a
// hand-written query from turning into a proxied megabyte.
const maxCharSpec = 16 << 10

// parseView3DCharURL validates -view3d-char-url. Only a dashboard root is
// accepted, so a configured query or fragment cannot silently change the
// forwarded request; credentials in the URL are kept and used by the client.
func parseView3DCharURL(raw string) (*url.URL, error) {
	raw = strings.TrimSpace(raw)
	if raw == "" {
		return nil, nil
	}
	u, err := url.Parse(raw)
	if err != nil {
		return nil, err
	}
	if (u.Scheme != "http" && u.Scheme != "https") || u.Host == "" {
		return nil, errors.New("needs an http(s) URL")
	}
	if u.RawQuery != "" || u.Fragment != "" {
		return nil, errors.New("name only the dashboard root")
	}
	u.Path = strings.TrimRight(u.Path, "/")
	return u, nil
}

// view3DCharHandler answers the 3D viewer's character-model request with the
// spec from the live frame. A configured forever-agent dashboard does the
// export (it owns the client data and its own cache); without one, the scene
// folder's exported chars/ cache is served so an operator can bring models in
// ahead of time. Any miss is a 404 the viewer answers with the race
// miniature.
func view3DCharHandler(scene *scene3d.Dir, target *url.URL) http.HandlerFunc {
	client := &http.Client{Timeout: 15 * time.Second}
	return func(w http.ResponseWriter, r *http.Request) {
		spec := r.URL.Query().Get("spec")
		if spec == "" || len(spec) > maxCharSpec {
			writeJSONError(w, http.StatusBadRequest, "bad spec")
			return
		}

		if target != nil {
			forwardCharacterModel(w, r, client, target, spec)
			return
		}

		full := scene.CharGLB(spec)
		if full == "" {
			writeJSONError(w, http.StatusNotFound, "no character model")
			return
		}
		w.Header().Set("Content-Type", "model/gltf-binary")
		w.Header().Set("Cache-Control", "private, max-age=300")
		http.ServeFile(w, r, full)
	}
}

// forwardCharacterModel asks the forever-agent dashboard for the same spec and
// passes its answer through. The browser stays on the dashboard's origin, so
// the viewer needs no CORS setup and no knowledge of where the agent runs.
func forwardCharacterModel(w http.ResponseWriter, r *http.Request, client *http.Client, target *url.URL, spec string) {
	u := *target
	u.Path = strings.TrimRight(u.Path, "/") + "/api/view3d/char"
	u.RawQuery = url.Values{"spec": {spec}}.Encode()

	req, err := http.NewRequestWithContext(r.Context(), http.MethodGet, u.String(), nil)
	if err != nil {
		writeJSONError(w, http.StatusBadGateway, "character model service unavailable")
		return
	}
	resp, err := client.Do(req)
	if err != nil {
		log.Printf("[View3D] character model request to %s failed: %v", target.Redacted(), err)
		writeJSONError(w, http.StatusBadGateway, "character model service unreachable")
		return
	}
	defer resp.Body.Close()

	if resp.StatusCode != http.StatusOK {
		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(resp.StatusCode)
		_, _ = io.Copy(w, io.LimitReader(resp.Body, 4<<10))
		return
	}
	// The agent's own login page or a proxy error page also answers 200. A
	// body that is not a GLB would be cached as a broken model, so refuse it
	// and let the viewer draw the race miniature.
	contentType := resp.Header.Get("Content-Type")
	if !strings.HasPrefix(contentType, "model/gltf-binary") && !strings.HasPrefix(contentType, "application/octet-stream") {
		log.Printf("[View3D] character model service answered %q, not a GLB", contentType)
		writeJSONError(w, http.StatusBadGateway, "character model service answered no model")
		return
	}
	w.Header().Set("Content-Type", "model/gltf-binary")
	w.Header().Set("Cache-Control", "private, max-age=300")
	w.WriteHeader(http.StatusOK)
	if _, err := io.Copy(w, io.LimitReader(resp.Body, 64<<20)); err != nil {
		log.Printf("[View3D] forwarding a character model failed: %v", err)
	}
}
