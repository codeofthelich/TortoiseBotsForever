package main

import (
	"encoding/json"
	"io"
	"log"
	"net/http"
	"net/url"
	"sort"
	"strconv"
	"strings"
	"time"

	"tortoise-observability/internal/model"
	"tortoise-observability/internal/scene3d"
	"tortoise-observability/internal/state"
)

// view3DLiveID is the slot id the 3D component's picker passes back in
// ?id=. It names one map and instance copy, with an optional focus guid.
func view3DLiveID(mapID, instance, focus uint32) string {
	id := "m" + strconv.FormatUint(uint64(mapID), 10) + "i" + strconv.FormatUint(uint64(instance), 10)
	if focus != 0 {
		id += "g" + strconv.FormatUint(uint64(focus), 10)
	}
	return id
}

// parseView3DLiveID reads m<map>i<instance>[g<guid>]. An empty id is not an
// error: the live handler then picks the first slot. A malformed id is.
func parseView3DLiveID(id string) (mapID, instance, focus uint32, ok bool) {
	rest, found := strings.CutPrefix(id, "m")
	if !found {
		return 0, 0, 0, false
	}
	mapRaw, rest, found := strings.Cut(rest, "i")
	if !found {
		return 0, 0, 0, false
	}
	mapValue, err := strconv.ParseUint(mapRaw, 10, 32)
	if err != nil || mapValue > 9999 {
		return 0, 0, 0, false
	}
	instRaw, focusRaw, hasFocus := strings.Cut(rest, "g")
	instValue, err := strconv.ParseUint(instRaw, 10, 32)
	if err != nil {
		return 0, 0, 0, false
	}
	if hasFocus {
		focusValue, err := strconv.ParseUint(focusRaw, 10, 32)
		if err != nil {
			return 0, 0, 0, false
		}
		focus = uint32(focusValue)
	}
	return uint32(mapValue), uint32(instValue), focus, true
}

// view3DStateHandler answers /api/state, the picker contract the agent's 3D
// component reads: one "agent" per map and instance copy that holds units. The
// dashboard's own 3D tab builds the same list from the roster; this route keeps
// the component's header working when it is opened directly.
func view3DStateHandler(store *state.Store) http.HandlerFunc {
	type agent struct {
		ID        string `json:"id"`
		Kind      string `json:"kind"`
		Character string `json:"character"`
		Online    bool   `json:"online"`
	}
	return func(w http.ResponseWriter, r *http.Request) {
		agents := []agent{}
		for _, slot := range store.View3DSlots() {
			place := "open world"
			if slot.Instance != 0 {
				place = "copy " + strconv.FormatUint(uint64(slot.Instance), 10)
			}
			slotWords := "Map " + strconv.FormatUint(uint64(slot.MapID), 10) + " · " + place + " · " + plural(slot.Count, "unit")
			agents = append(agents, agent{
				ID:        view3DLiveID(slot.MapID, slot.Instance, 0),
				Kind:      "forever",
				Character: slotWords,
				Online:    true,
			})
			for _, unit := range slot.Units {
				label := "Follow " + unit.Name + " · L" + strconv.FormatUint(uint64(unit.Level), 10)
				if unit.Class != "" {
					label += " " + strings.ToUpper(unit.Class[:1]) + unit.Class[1:]
				}
				if unit.Player {
					label += " · player"
				}
				agents = append(agents, agent{
					ID:        view3DLiveID(slot.MapID, slot.Instance, unit.GUID),
					Kind:      "forever",
					Character: label,
					Online:    true,
				})
			}
		}
		writeJSON(w, map[string]any{"agents": agents})
	}
}

// view3DLiveHandler serves one live frame of the roster for the 3D component.
// The frame is a projection of the snapshot the world thread already built, so
// a poll costs no world-thread work, no database read and no new datagram. The
// component treats a non-live answer as "no serve" and clears its markers.
func view3DLiveHandler(store *state.Store, live view3DLiveSource) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rawID := strings.TrimSpace(r.URL.Query().Get("id"))
		var mapID, instance, focus uint32
		if rawID != "" {
			var ok bool
			mapID, instance, focus, ok = parseView3DLiveID(rawID)
			if !ok {
				writeJSONError(w, http.StatusBadRequest, "bad id")
				return
			}
		} else {
			slots := store.View3DSlots()
			if len(slots) == 0 {
				writeJSON(w, map[string]any{"mode": "live", "state": "waiting", "reason": "the roster holds no units yet"})
				return
			}
			mapID, instance = slots[0].MapID, slots[0].Instance
		}

		frame := store.View3DFrame(mapID, instance, focus, state.MaxView3DUnits)
		commanders := store.Commanders()
		applyView3DCommanderData(&frame, commanders)
		applyView3DCombat(&frame, commanders, live)
		resolveView3DTargets(&frame)
		focusGuid, _ := strconv.ParseUint(frame.Focus, 10, 32)
		frame.Agent = view3DLiveID(mapID, instance, uint32(focusGuid))
		if frame.State != "live" {
			w.Header().Set("Content-Type", "application/json")
			w.WriteHeader(http.StatusServiceUnavailable)
			_ = json.NewEncoder(w).Encode(frame)
			return
		}
		writeJSON(w, frame)
	}
}

// view3DSceneHandler answers the scene request with no navigation mesh. This
// dashboard has no navmesh reader, so the component's own note says the ground
// is not drawn and only the units appear; an error would only read as a broken
// daemon. The query is validated as the component sends it (map and at most 49
// tiles, each 0-63), so a malformed request is still a 400.
func view3DSceneHandler(agent *url.URL) http.HandlerFunc {
	client := &http.Client{Timeout: 30 * time.Second}
	return func(w http.ResponseWriter, r *http.Request) {
		q := r.URL.Query()
		mapRaw := q.Get("map")
		mapValue, err := strconv.ParseUint(mapRaw, 10, 32)
		if mapRaw == "" || err != nil || mapValue > 9999 {
			writeJSONError(w, http.StatusBadRequest, "bad map")
			return
		}
		tilesRaw := q.Get("tiles")
		if tilesRaw == "" {
			writeJSONError(w, http.StatusBadRequest, "bad tiles")
			return
		}
		tiles := strings.Split(tilesRaw, ",")
		if len(tiles) > 49 {
			writeJSONError(w, http.StatusBadRequest, "bad tiles")
			return
		}
		for _, tile := range tiles {
			rowRaw, colRaw, found := strings.Cut(tile, ":")
			if !found {
				writeJSONError(w, http.StatusBadRequest, "bad tiles")
				return
			}
			row, rErr := strconv.Atoi(rowRaw)
			col, cErr := strconv.Atoi(colRaw)
			if rErr != nil || cErr != nil || row < 0 || row > 63 || col < 0 || col > 63 {
				writeJSONError(w, http.StatusBadRequest, "bad tiles")
				return
			}
		}
		if agent != nil {
			forwardView3D(w, r, client, agent, "/api/view3d/scene", url.Values{"map": {mapRaw}, "tiles": {tilesRaw}}, maxSceneBytes, "application/json")
			return
		}
		writeJSON(w, map[string]any{
			"map":       uint32(mapValue),
			"format":    "none",
			"tiles":     []any{},
			"triangles": 0,
			"truncated": false,
			"note":      "No navigation mesh on this dashboard: the ground is not drawn.",
		})
	}
}

// view3DVmapHandler forwards the request for a map's collision geometry (the server's vmaps: walls, floors, stairs of
// every building and dungeon, untextured) to the forever-agent dashboard, which reads them. Without one it is a 404 and
// the view keeps drawing the navmesh.
func view3DVmapHandler(agent *url.URL) http.HandlerFunc {
	client := &http.Client{Timeout: 60 * time.Second}
	return func(w http.ResponseWriter, r *http.Request) {
		q := r.URL.Query()
		mapRaw := q.Get("map")
		if mapValue, err := strconv.ParseUint(mapRaw, 10, 32); mapRaw == "" || err != nil || mapValue > 9999 {
			writeJSONError(w, http.StatusBadRequest, "bad map")
			return
		}
		query := url.Values{"map": {mapRaw}}
		if bbox := q.Get("bbox"); bbox != "" {
			parts := strings.Split(bbox, ",")
			if len(parts) != 4 {
				writeJSONError(w, http.StatusBadRequest, "bad bbox")
				return
			}
			for _, p := range parts {
				if v, err := strconv.ParseFloat(p, 64); err != nil || v < -20000 || v > 20000 {
					writeJSONError(w, http.StatusBadRequest, "bad bbox")
					return
				}
			}
			query.Set("bbox", bbox)
		}
		if agent == nil {
			writeJSONError(w, http.StatusNotFound, "no collision geometry on this dashboard")
			return
		}
		forwardView3D(w, r, client, agent, "/api/view3d/vmap", query, maxSceneBytes, "application/json")
	}
}

// maxSceneBytes bounds one forwarded scene answer (49 navmesh tiles of a
// dense map are a few MiB; the agent caps its own answer too).
const maxSceneBytes = 48 << 20

// forwardView3D passes one 3D-view request to the forever-agent dashboard that
// owns the navmesh and the client data, and its answer back. The browser stays
// on this dashboard's origin, so the component needs no CORS setup. A body of
// another type than want (the agent's login page, a proxy's error page) is
// refused, so the component never caches a broken answer.
func forwardView3D(w http.ResponseWriter, r *http.Request, client *http.Client, agent *url.URL, path string, query url.Values, limit int64, want string) {
	u := *agent
	u.Path = strings.TrimRight(u.Path, "/") + path
	u.RawQuery = query.Encode()
	req, err := http.NewRequestWithContext(r.Context(), http.MethodGet, u.String(), nil)
	if err != nil {
		writeJSONError(w, http.StatusBadGateway, "3D service unavailable")
		return
	}
	// A browser that takes gzip gets the agent's compressed body as it is (a map's geometry is tens of MiB of JSON
	// before compression); asking for it explicitly stops the client from inflating it here.
	gz := strings.Contains(r.Header.Get("Accept-Encoding"), "gzip")
	if gz {
		req.Header.Set("Accept-Encoding", "gzip")
	}
	resp, err := client.Do(req)
	if err != nil {
		log.Printf("[View3D] %s request to %s failed: %v", path, agent.Redacted(), err)
		writeJSONError(w, http.StatusBadGateway, "3D service unreachable")
		return
	}
	defer resp.Body.Close()
	ct := resp.Header.Get("Content-Type")
	if resp.StatusCode == http.StatusOK && want != "" && !strings.HasPrefix(ct, want) {
		log.Printf("[View3D] %s answered %q, not %s", path, ct, want)
		writeJSONError(w, http.StatusBadGateway, "3D service answered something else")
		return
	}
	if ct != "" {
		w.Header().Set("Content-Type", ct)
	}
	if ce := resp.Header.Get("Content-Encoding"); gz && ce != "" {
		w.Header().Set("Content-Encoding", ce)
		w.Header().Set("Vary", "Accept-Encoding")
	}
	w.Header().Set("Cache-Control", "private, max-age=300")
	w.WriteHeader(resp.StatusCode)
	_, _ = io.Copy(w, io.LimitReader(resp.Body, limit))
}

// view3DAssetsHandler serves the exported scene files: from the local scene
// folder when one is set, else from the forever-agent dashboard, else 404.
func view3DAssetsHandler(scene *scene3d.Dir, agent *url.URL) http.HandlerFunc {
	client := &http.Client{Timeout: 60 * time.Second}
	return func(w http.ResponseWriter, r *http.Request) {
		if scene != nil || agent == nil {
			scene.Handle(w, r)
			return
		}
		path := r.PathValue("path")
		if !scene3d.ValidAsset(path) {
			writeJSONError(w, http.StatusNotFound, "no such asset")
			return
		}
		forwardView3D(w, r, client, agent, "/api/view3d/assets/"+path, nil, 64<<20, "")
	}
}

func plural(n int, noun string) string {
	if n == 1 {
		return "1 " + noun
	}
	return strconv.Itoa(n) + " " + noun + "s"
}

// appendView3DAura merges one aura into a unit's list by spell id: duplicate casters' rows become one with the stacks
// adding up and the longest time left. An absent stacks field (0) means one stack.
func appendView3DAura(list []model.View3DAura, a model.View3DAura) []model.View3DAura {
	if a.ID != 0 {
		for i := range list {
			if list[i].ID != a.ID {
				continue
			}
			stacks, add := list[i].Stacks, a.Stacks
			if stacks == 0 {
				stacks = 1
			}
			if add == 0 {
				add = 1
			}
			list[i].Stacks = stacks + add
			if a.LeftMS > list[i].LeftMS {
				list[i].LeftMS = a.LeftMS
			}
			if list[i].Name == "" {
				list[i].Name = a.Name
			}
			if list[i].Dispel == "" {
				list[i].Dispel = a.Dispel
			}
			list[i].Debuff = list[i].Debuff || a.Debuff
			return list
		}
	}
	return append(list, a)
}

func mergeView3DAuras(list []model.View3DAura) []model.View3DAura {
	if len(list) < 2 {
		return list
	}
	out := make([]model.View3DAura, 0, len(list))
	for _, a := range list {
		out = appendView3DAura(out, a)
	}
	return out
}

// applyView3DCommanderData adds what only the commander report knows: each
// followed bot's newest action and cast, and the hostile units around a
// followed party. Positions and health of bots still come from the roster; a
// mob's Z is the lead's, because the commander report carries no height.
func applyView3DCommanderData(frame *model.View3DFrame, view model.CommandersView) {
	if frame.State != "live" {
		return
	}
	nowMS := time.Now().UnixMilli()
	bots := make(map[uint32]model.CommanderBot)
	commanders := make(map[string]bool)
	ownerClass := make(map[string]string)
	for i := range frame.Units {
		frame.Units[i].Auras = mergeView3DAuras(frame.Units[i].Auras)
		if frame.Units[i].Class != "" {
			ownerClass[frame.Units[i].ID] = frame.Units[i].Class
		}
	}
	if len(view.Commanders) == 0 {
		return
	}
	for _, binding := range view.Commanders {
		if binding.CommanderGUID != 0 {
			commanders[strconv.FormatUint(uint64(binding.CommanderGUID), 10)] = true
		}
		for _, bot := range binding.Bots {
			bots[bot.GUID] = bot
			if bot.Class != "" {
				ownerClass[strconv.FormatUint(uint64(bot.GUID), 10)] = bot.Class
			}
		}
	}
	inFrame := make(map[uint32]bool, len(frame.Units))
	for i := range frame.Units {
		id, err := strconv.ParseUint(frame.Units[i].ID, 10, 32)
		if err != nil {
			continue
		}
		guid := uint32(id)
		inFrame[guid] = true
		if commanders[frame.Units[i].ID] {
			frame.Units[i].Role = ""
		}
		bot, ok := bots[guid]
		if !ok {
			continue
		}
		if bot.Action != "" {
			frame.Units[i].Action = bot.Action
		} else if frame.Units[i].Action == "" {
			frame.Units[i].Action = commanderStateWord(bot.State)
		}
		if bot.Cast != "" {
			target := bot.CastTarget
			if target == "" {
				target = bot.Target
			}
			left := bot.CastLeftMS
			if bot.CastEndMS > 0 {
				if ms := bot.CastEndMS - nowMS; ms > 0 {
					left = uint32(ms)
				} else {
					left = 0
				}
			}
			frame.Units[i].Cast = bot.Cast
			frame.Units[i].CastInfo = &model.View3DCast{ID: bot.CastID, Name: bot.Cast, LeftMS: left,
				TotalMS: bot.CastTotalMS, Target: target, EndMS: bot.CastEndMS, Channel: bot.Channel == 1}
		}
		if role := view3DRole(bot.Role); role != "" {
			frame.Units[i].Role = role
		}
		for _, a := range bot.Debuffs {
			frame.Units[i].Auras = appendView3DAura(frame.Units[i].Auras, view3DAura(a, true))
		}
	}

	type nearby struct {
		unit model.View3DUnit
		d2   float64
	}
	focusX, focusY := 0.0, 0.0
	if len(frame.Units) > 0 {
		focusX, focusY = frame.Units[0].X, frame.Units[0].Y
	}
	var mobs []nearby
	for _, binding := range view.Commanders {
		// The mobs stand around the binding's lead (MobsMap is the lead's map): a lead on another map than the frame
		// (a bot left behind in the open world while the party is in a dungeon) brings mobs that are not here.
		anchorZ := 0.0
		relevant := false
		leadMap, leadKnown := binding.MobsMap, binding.MobsMap != 0
		for _, bot := range binding.Bots {
			if bot.Lead || bot.Name == binding.Lead {
				leadMap, leadKnown = bot.MapID, true
				anchorZ = bot.Z
			}
		}
		for _, bot := range binding.Bots {
			if inFrame[bot.GUID] {
				relevant = true
				if !leadKnown {
					anchorZ = bot.Z
				}
				break
			}
		}
		if !relevant || (leadKnown && leadMap != frame.MapID) {
			continue
		}
		if frame.Run == nil && binding.Run != nil {
			frame.Run = view3DRun(binding.Run, binding.Commander)
		}
		for _, mob := range binding.Mobs {
			if mob.ID == "" {
				continue
			}
			kind := "neutral"
			if mob.Reaction == "h" {
				kind = "hostile"
			}
			z, zApprox := anchorZ, true
			if mob.Z != nil {
				z, zApprox = *mob.Z, false
			}
			hp, maxHP := mob.HP, uint32(100)
			if mob.CurHP != nil && mob.MaxHP != nil {
				hp, maxHP = *mob.CurHP, *mob.MaxHP
			}
			unit := model.View3DUnit{
				ID: mob.ID, Name: mob.Name, Kind: kind, Level: mob.Level,
				X: mob.X, Y: mob.Y, Z: z, HP: hp, MaxHP: maxHP,
				Target: mob.Victim, Action: mob.Cast, Dead: strings.Contains(mob.Flags, "d"),
				Rank: view3DRank(mob.Rank), Shape: mob.Shape, ZApprox: zApprox,
			}
			for _, a := range mob.Auras {
				unit.Auras = appendView3DAura(unit.Auras, view3DAura(a, false))
			}
			if mob.O != nil {
				unit.Facing = *mob.O
			}
			if mob.CastID != 0 || mob.Cast != "" {
				left := mob.CastLeftMS
				if mob.CastEndMS > 0 {
					if ms := mob.CastEndMS - nowMS; ms > 0 {
						left = uint32(ms)
					} else {
						left = 0
					}
				}
				unit.Cast = mob.Cast
				unit.CastInfo = &model.View3DCast{ID: mob.CastID, Name: mob.Cast, LeftMS: left, TotalMS: mob.CastTotalMS,
					Target: mob.CastTarget, EndMS: mob.CastEndMS, Channel: mob.Channel == 1}
			}
			dx, dy := unit.X-focusX, unit.Y-focusY
			mobs = append(mobs, nearby{unit: unit, d2: dx*dx + dy*dy})
		}
		for _, own := range binding.Owned {
			if own.ID == "" {
				continue
			}
			ownerID := strconv.FormatUint(uint64(own.Owner), 10)
			unit := model.View3DUnit{
				ID: own.ID, Name: own.Name, Kind: "pet", Owner: ownerID, Summon: view3DSummon(own.Kind),
				Class: ownerClass[ownerID], X: own.X, Y: own.Y, Z: own.Z, Facing: own.O, HP: own.HP, MaxHP: 100,
			}
			dx, dy := unit.X-focusX, unit.Y-focusY
			mobs = append(mobs, nearby{unit: unit, d2: dx*dx + dy*dy})
		}
	}
	if len(mobs) == 0 {
		return
	}
	sort.Slice(mobs, func(i, j int) bool { return mobs[i].d2 < mobs[j].d2 })
	room := state.MaxView3DUnits - len(frame.Units)
	if room <= 0 {
		return
	}
	add := mobs
	if len(add) > room {
		add = add[:room]
		frame.Note = "Showing the nearest " + strconv.Itoa(room) + " nearby units as well."
	}
	for _, m := range add {
		frame.Units = append(frame.Units, m.unit)
	}
	frame.Total += len(add)
	frame.Shown = len(frame.Units)
}

// resolveView3DTargets turns a creature's target key into the id of the unit the frame draws: the module names a
// player by its whole key (a high type part above the low 32 bits) while the frame names him by his guid, so a key
// that is not a frame id is looked up by its low 32 bits among the players and bots shown.
func resolveView3DTargets(frame *model.View3DFrame) {
	ids := make(map[string]bool, len(frame.Units))
	players := make(map[uint64]string)
	pets := make(map[uint64]string)
	for _, u := range frame.Units {
		ids[u.ID] = true
		if g, err := strconv.ParseUint(u.ID, 10, 64); err == nil {
			if u.Kind == "agent" || u.Kind == "party" {
				players[g] = u.ID
			}
			if u.Kind == "pet" {
				pets[g&0xffffffff] = u.ID
			}
		}
	}
	fix := func(t string) string {
		if t == "" || ids[t] {
			return t
		}
		key, err := strconv.ParseUint(t, 10, 64)
		if err != nil {
			return t
		}
		if id, ok := players[key&0xffffffff]; ok {
			return id
		}
		if id, ok := pets[key&0xffffffff]; ok {
			return id
		}
		return t
	}
	for i := range frame.Units {
		frame.Units[i].Target = fix(frame.Units[i].Target)
		if c := frame.Units[i].CastInfo; c != nil {
			c.Target = fix(c.Target)
		}
	}
}

// view3DRun copies the dungeon run of the binding the frame shows: the plan, the current step and the next steps with
// their places, which the view draws as the route (numbered pins, the next boss highlighted).
func view3DRun(r *model.CommanderRun, commander string) *model.View3DRun {
	out := &model.View3DRun{Plan: r.Plan, State: r.State, Step: r.Step, Steps: r.Steps, Leg: r.Leg, Kind: r.Kind,
		Phase: r.Phase, Label: r.Label, Note: r.Note, Commander: commander}
	for _, st := range r.PlanSteps {
		out.PlanSteps = append(out.PlanSteps, model.View3DRunStep{Index: st.Index, Kind: st.Kind, X: st.X, Y: st.Y, Z: st.Z,
			Radius: st.Radius, Entry: st.Entry, Name: st.Name, Label: st.Label, Skipped: st.Skipped})
	}
	return out
}

func view3DSummon(k string) string {
	switch k {
	case "p":
		return "pet"
	case "t":
		return "totem"
	case "g":
		return "guardian"
	}
	return "guardian"
}

// view3DRank spells the module's one-letter creature rank out.
func view3DRank(r string) string {
	switch r {
	case "b":
		return "boss"
	case "e":
		return "elite"
	case "r":
		return "rare"
	}
	return ""
}

// view3DAura copies one module aura into the frame's shape.
func view3DAura(a model.CommanderAura, debuff bool) model.View3DAura {
	dispel := map[string]string{"m": "magic", "c": "curse", "p": "poison", "d": "disease"}[a.Dispel]
	return model.View3DAura{ID: a.ID, Name: a.Name, Stacks: a.Stacks, LeftMS: a.LeftMS, Debuff: debuff, Dispel: dispel}
}

func commanderStateWord(s string) string {
	switch s {
	case "c":
		return "combat"
	case "n":
		return "non-combat"
	case "d":
		return "dead"
	case "r":
		return "reaction"
	}
	return ""
}

func writeJSONError(w http.ResponseWriter, code int, message string) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	_ = json.NewEncoder(w).Encode(map[string]string{"status": "error", "message": message})
}
