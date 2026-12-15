package main

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"tortoise-observability/internal/model"
	"tortoise-observability/internal/ringbuf"
	"tortoise-observability/internal/state"
)

func TestParseView3DLiveID(t *testing.T) {
	good := []struct {
		id                     string
		mapID, instance, focus uint32
	}{
		{"m0i0", 0, 0, 0},
		{"m70i5", 70, 5, 0},
		{"m9999i4294967295", 9999, 4294967295, 0},
		{"m0i0g123", 0, 0, 123},
	}
	for _, tc := range good {
		m, inst, focus, ok := parseView3DLiveID(tc.id)
		if !ok || m != tc.mapID || inst != tc.instance || focus != tc.focus {
			t.Errorf("%q: %d %d %d %v", tc.id, m, inst, focus, ok)
		}
	}
	for _, id := range []string{"", "x", "m", "mi", "m0", "m0i", "m10000i0", "m0i0g", "m0i0gx", "-1i0", "m0i-1"} {
		if _, _, _, ok := parseView3DLiveID(id); ok {
			t.Errorf("%q must be refused", id)
		}
	}
	if got := view3DLiveID(70, 5, 123); got != "m70i5g123" {
		t.Errorf("id: %q", got)
	}
}

func view3DTestStore(t *testing.T) *state.Store {
	t.Helper()
	s := state.New(state.Config{BotTTL: 8 * time.Second, RosterTTL: 30 * time.Second}, ringbuf.New(16))
	s.ApplyHeartbeat(&model.HeartbeatPayload{V: model.ProtocolVersion, Seq: 1, Type: "HEARTBEAT", BotsCount: 2})
	inst := uint32(5)
	s.ApplyBatch(&model.BotBatchPayload{V: model.ProtocolVersion, Seq: 1, Type: "BOT_BATCH", BatchIndex: 0, TotalBatches: 1,
		Bots: []model.BotSnapshot{
			{GUID: 1, Name: "Tank", MapID: 70, Instance: &inst, X: 0, Y: 0, Z: 10, O: 1, HP: 100, MaxHP: 100, State: "idle"},
			{GUID: 2, Name: "Healer", MapID: 70, Instance: &inst, X: 5, Y: 0, Z: 10, O: 0, HP: 50, MaxHP: 80, State: "combat"},
			{GUID: 3, Name: "Other", MapID: 0, X: 1, Y: 2, Z: 3, HP: 1, MaxHP: 1, State: "idle"},
		}})
	return s
}

func TestView3DLiveHandler(t *testing.T) {
	s := view3DTestStore(t)
	h := view3DLiveHandler(s, nil)

	req := httptest.NewRequest(http.MethodGet, "/api/view3d/live?id=m70i5g2", nil)
	rec := httptest.NewRecorder()
	h(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("status %d: %s", rec.Code, rec.Body.String())
	}
	var frame model.View3DFrame
	if err := json.Unmarshal(rec.Body.Bytes(), &frame); err != nil {
		t.Fatal(err)
	}
	if frame.State != "live" || frame.MapID != 70 || frame.Instance == nil || *frame.Instance != 5 {
		t.Fatalf("frame: %+v", frame)
	}
	if frame.Focus != "2" || frame.Agent != "m70i5g2" || len(frame.Units) != 2 {
		t.Fatalf("focus/agent/units: %+v", frame)
	}
	if frame.Units[0].Kind != "agent" {
		t.Errorf("focus unit kind %q", frame.Units[0].Kind)
	}

	bad := httptest.NewRecorder()
	h(bad, httptest.NewRequest(http.MethodGet, "/api/view3d/live?id=nonsense", nil))
	if bad.Code != http.StatusBadRequest {
		t.Fatalf("bad id status %d", bad.Code)
	}

	// Without an id the first slot (lowest map) is picked.
	any := httptest.NewRecorder()
	h(any, httptest.NewRequest(http.MethodGet, "/api/view3d/live", nil))
	if any.Code != http.StatusOK {
		t.Fatalf("no id status %d: %s", any.Code, any.Body.String())
	}
	if err := json.Unmarshal(any.Body.Bytes(), &frame); err != nil {
		t.Fatal(err)
	}
	if frame.MapID != 0 || frame.Total != 1 {
		t.Fatalf("first slot: %+v", frame)
	}
}

func TestView3DLiveHandlerWaiting(t *testing.T) {
	s := state.New(state.Config{BotTTL: 8 * time.Second}, ringbuf.New(16))
	h := view3DLiveHandler(s, nil)
	rec := httptest.NewRecorder()
	h(rec, httptest.NewRequest(http.MethodGet, "/api/view3d/live?id=m0i0", nil))
	if rec.Code != http.StatusServiceUnavailable {
		t.Fatalf("status %d", rec.Code)
	}
	var frame model.View3DFrame
	if err := json.Unmarshal(rec.Body.Bytes(), &frame); err != nil {
		t.Fatal(err)
	}
	if frame.State != "waiting" {
		t.Fatalf("state %q", frame.State)
	}
}

func TestView3DStateHandler(t *testing.T) {
	s := view3DTestStore(t)
	rec := httptest.NewRecorder()
	view3DStateHandler(s)(rec, httptest.NewRequest(http.MethodGet, "/api/state", nil))
	if rec.Code != http.StatusOK {
		t.Fatalf("status %d", rec.Code)
	}
	var doc struct {
		Agents []struct {
			ID        string `json:"id"`
			Kind      string `json:"kind"`
			Character string `json:"character"`
			Online    bool   `json:"online"`
		} `json:"agents"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &doc); err != nil {
		t.Fatal(err)
	}
	if len(doc.Agents) != 5 {
		t.Fatalf("agents: %+v", doc.Agents)
	}
	if doc.Agents[0].ID != "m0i0" || doc.Agents[0].Kind != "forever" || !doc.Agents[0].Online {
		t.Errorf("open world slot: %+v", doc.Agents[0])
	}
	if doc.Agents[1].ID != "m0i0g3" || doc.Agents[1].Character != "Follow Other · L0" {
		t.Errorf("open world unit: %+v", doc.Agents[1])
	}
	if doc.Agents[2].ID != "m70i5" || doc.Agents[2].Character != "Map 70 · copy 5 · 2 units" {
		t.Errorf("copy slot: %+v", doc.Agents[2])
	}
	if doc.Agents[3].ID != "m70i5g2" || doc.Agents[3].Character != "Follow Healer · L0" {
		t.Errorf("copy unit: %+v", doc.Agents[3])
	}
}

func TestView3DSceneHandler(t *testing.T) {
	h := view3DSceneHandler(nil)
	rec := httptest.NewRecorder()
	h(rec, httptest.NewRequest(http.MethodGet, "/api/view3d/scene?map=70&tiles=30:30,31:30", nil))
	if rec.Code != http.StatusOK {
		t.Fatalf("status %d", rec.Code)
	}
	var doc struct {
		Map   uint32 `json:"map"`
		Tiles []any  `json:"tiles"`
		Note  string `json:"note"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &doc); err != nil {
		t.Fatal(err)
	}
	if doc.Map != 70 || len(doc.Tiles) != 0 || doc.Note == "" {
		t.Fatalf("scene: %+v", doc)
	}
	for _, q := range []string{"", "?map=x&tiles=0:0", "?map=10000&tiles=0:0", "?map=0", "?map=0&tiles=0", "?map=0&tiles=0:64", "?map=0&tiles=0:0,1:x"} {
		bad := httptest.NewRecorder()
		h(bad, httptest.NewRequest(http.MethodGet, "/api/view3d/scene"+q, nil))
		if bad.Code != http.StatusBadRequest {
			t.Errorf("%q: status %d", q, bad.Code)
		}
	}
}

func TestApplyView3DCommanderData(t *testing.T) {
	o := 1.25
	frame := model.View3DFrame{
		State: "live", MapID: 70, Total: 1, Shown: 1,
		Units: []model.View3DUnit{{ID: "1", Name: "Tank", X: 0, Y: 0, Z: 10, Action: "idle"}},
	}
	view := model.CommandersView{Fresh: true, Commanders: []model.CommanderBinding{{
		Commander: "Lead",
		Bots: []model.CommanderBot{
			{GUID: 1, Name: "Tank", Z: 10, Action: "Attacking", Cast: "Fireball", CastTarget: "2"},
			{GUID: 2, Name: "Healer", Action: "", State: "c"},
		},
		Mobs: []model.CommanderMob{
			{ID: "900001", Name: "Boss", Reaction: "h", HP: 80, X: 5, Y: 0, Level: 60, O: &o,
				CastID: 18435, Cast: "Wing Buffet", CastLeftMS: 1200, CastTotalMS: 2000, CastTarget: "1", CastEndMS: time.Now().UnixMilli() + 1200},
			{ID: "900002", Name: "Rat", Reaction: "n", HP: 10, X: 100, Y: 0},
		},
	}}}
	applyView3DCommanderData(&frame, view)
	if frame.Units[0].Action != "Attacking" || frame.Units[0].CastInfo == nil || frame.Units[0].Cast != "Fireball" || frame.Units[0].CastInfo.Target != "2" {
		t.Fatalf("bot action/cast: %+v", frame.Units[0])
	}
	if len(frame.Units) != 3 || frame.Shown != 3 || frame.Total != 3 {
		t.Fatalf("mobs: units=%d shown=%d total=%d", len(frame.Units), frame.Shown, frame.Total)
	}
	boss := frame.Units[1]
	if boss.ID != "900001" || boss.Kind != "hostile" || boss.Z != 10 || boss.MaxHP != 100 || boss.CastInfo == nil ||
		boss.CastInfo.ID != 18435 || boss.CastInfo.LeftMS == 0 || boss.CastInfo.TotalMS != 2000 {
		t.Fatalf("boss unit: %+v cast %+v", boss, boss.CastInfo)
	}
	if frame.Units[2].ID != "900002" || frame.Units[2].Kind != "neutral" {
		t.Fatalf("nearest mobs first: %+v", frame.Units[2])
	}
}

// Party casts carry the spell id, timing and target, bot roles reach the unit, the real player commander has no role,
// duplicate auras merge by spell id, and a hostile mob's real health reaches the frame.
func TestApplyView3DCommanderDataCastsRolesAurasHealth(t *testing.T) {
	nowMS := time.Now().UnixMilli()
	maxHP, curHP := uint32(120000), uint32(89800)
	frame := model.View3DFrame{State: "live", MapID: 70, Units: []model.View3DUnit{
		{ID: "1", Name: "Commander", Kind: "agent", Class: "warrior", Role: "tank"},
		{ID: "2", Name: "Healer", Kind: "party", Class: "priest", Role: "dps"},
		{ID: "3", Name: "Mage", Kind: "party", Class: "mage"},
	}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{
		Commander: "Commander", CommanderGUID: 1, Lead: "Healer",
		Bots: []model.CommanderBot{
			{GUID: 2, Name: "Healer", Class: "priest", Role: "healer", Lead: true, MapID: 70,
				Cast: "Flash Heal", CastID: 116, CastLeftMS: 1200, CastTotalMS: 2500, CastTarget: "99",
				CastEndMS: nowMS + 900,
				Debuffs: []model.CommanderAura{
					{ID: 7057, Name: "Arugal's Gift", Stacks: 2, LeftMS: 4000, Dispel: "m"},
					{ID: 7057, Name: "Arugal's Gift", LeftMS: 9000, Dispel: "m"},
				}},
			{GUID: 3, Name: "Mage", Class: "mage", Role: "dps", MapID: 70},
		},
		Mobs: []model.CommanderMob{
			{ID: "900001", Name: "Boss", Reaction: "h", HP: 75, MaxHP: &maxHP, CurHP: &curHP, X: 1, Y: 2,
				Auras: []model.CommanderAura{
					{ID: 12544, Name: "Frost Armor", Stacks: 2, LeftMS: 3000},
					{ID: 12544, Name: "Frost Armor", LeftMS: 8000},
				}},
			{ID: "900002", Name: "Rat", Reaction: "n", HP: 40, X: 3, Y: 4},
		},
	}}}
	applyView3DCommanderData(&frame, view)
	byName := map[string]model.View3DUnit{}
	for _, u := range frame.Units {
		byName[u.Name] = u
	}
	if byName["Commander"].Role != "" || byName["Healer"].Role != "heal" || byName["Mage"].Role != "dps" {
		t.Fatalf("roles = commander %q healer %q mage %q", byName["Commander"].Role, byName["Healer"].Role, byName["Mage"].Role)
	}
	cast := byName["Healer"].CastInfo
	if cast == nil || cast.ID != 116 || cast.Name != "Flash Heal" || cast.TotalMS != 2500 || cast.Target != "99" ||
		cast.LeftMS == 0 || cast.LeftMS > 900 {
		t.Fatalf("party cast = %+v", cast)
	}
	if auras := byName["Healer"].Auras; len(auras) != 1 || auras[0].ID != 7057 || auras[0].Stacks != 3 ||
		auras[0].LeftMS != 9000 || !auras[0].Debuff || auras[0].Dispel != "magic" {
		t.Fatalf("merged debuffs = %+v", auras)
	}
	if boss := byName["Boss"]; boss.HP != 89800 || boss.MaxHP != 120000 {
		t.Fatalf("real mob health = %d/%d", boss.HP, boss.MaxHP)
	}
	if boss := byName["Boss"]; len(boss.Auras) != 1 || boss.Auras[0].ID != 12544 || boss.Auras[0].Stacks != 3 || boss.Auras[0].LeftMS != 8000 {
		t.Fatalf("merged mob auras = %+v", boss.Auras)
	}
	if rat := byName["Rat"]; rat.HP != 40 || rat.MaxHP != 100 {
		t.Fatalf("percent fallback health = %d/%d", rat.HP, rat.MaxHP)
	}
	out, err := json.Marshal(byName["Commander"])
	if err != nil || !strings.Contains(string(out), `"role":""`) {
		t.Fatalf("commander role must be explicit empty: %s (%v)", out, err)
	}
}

// A mob with a reported z stands at its own height without z_approx; a mob without one still uses the lead's height.
func TestApplyView3DCommanderDataMobZ(t *testing.T) {
	realZ := -12.5
	frame := model.View3DFrame{State: "live", MapID: 70, Units: []model.View3DUnit{{ID: "10", Name: "Tank", Z: 3}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{
		Commander: "Lead", Lead: "Tank",
		Bots: []model.CommanderBot{{GUID: 10, Name: "Tank", Lead: true, MapID: 70, Z: 3}},
		Mobs: []model.CommanderMob{
			{ID: "900001", Name: "Wolf", Reaction: "h", X: 1, Y: 2, Z: &realZ},
			{ID: "900002", Name: "Rat", Reaction: "n", X: 4, Y: 5},
		},
	}}}
	applyView3DCommanderData(&frame, view)
	if len(frame.Units) != 3 {
		t.Fatalf("units: %+v", frame.Units)
	}
	byName := map[string]model.View3DUnit{}
	for _, u := range frame.Units {
		byName[u.Name] = u
	}
	if wolf := byName["Wolf"]; wolf.Z != -12.5 || wolf.ZApprox {
		t.Fatalf("a reported z must clear z_approx: %+v", wolf)
	}
	if rat := byName["Rat"]; rat.Z != 3 || !rat.ZApprox {
		t.Fatalf("a mob without z keeps the lead-height guess: %+v", rat)
	}
}

// Owned pets, totems and guardians are frame units of kind pet, with their owner's frame id and class, and their
// real height and facing.
func TestApplyView3DCommanderDataOwned(t *testing.T) {
	frame := model.View3DFrame{State: "live", MapID: 70, Total: 1, Shown: 1,
		Units: []model.View3DUnit{{ID: "1", Name: "Warlock", Class: "warlock", X: 0, Y: 0, Z: 10}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{
		Commander: "Lead", Lead: "Tank",
		Bots: []model.CommanderBot{
			{GUID: 1, Name: "Warlock", Class: "warlock", MapID: 70},
			{GUID: 2, Name: "Shaman", Class: "shaman", MapID: 70},
		},
		Owned: []model.CommanderOwned{
			{ID: "17383894561650114753", Owner: 1, Entry: 416, Name: "Imp", Kind: "p", HP: 80, X: 1, Y: 2, Z: 3, O: 0.5},
			{ID: "17379391094613082370", Owner: 2, Entry: 5920, Name: "Stoneclaw Totem", Kind: "t", HP: 100, X: 3, Y: 4, Z: 5, O: 1.5},
			{ID: "17379391094613082371", Owner: 2, Entry: 18540, Name: "Infernal", Kind: "g", HP: 60, X: 5, Y: 6, Z: 7, O: 2.5},
		},
	}}}
	applyView3DCommanderData(&frame, view)
	if len(frame.Units) != 4 {
		t.Fatalf("owned units not added: %+v", frame.Units)
	}
	pets := map[string]model.View3DUnit{}
	for _, u := range frame.Units[1:] {
		pets[u.ID] = u
	}
	imp := pets["17383894561650114753"]
	if imp.Kind != "pet" || imp.Owner != "1" || imp.Summon != "pet" || imp.Class != "warlock" || imp.Z != 3 ||
		imp.Facing != 0.5 || imp.HP != 80 || imp.MaxHP != 100 || imp.ZApprox {
		t.Fatalf("imp unit: %+v", imp)
	}
	totem := pets["17379391094613082370"]
	if totem.Owner != "2" || totem.Summon != "totem" || totem.Class != "shaman" || totem.ZApprox {
		t.Fatalf("totem unit: %+v", totem)
	}
	if guardian := pets["17379391094613082371"]; guardian.Summon != "guardian" {
		t.Fatalf("guardian unit: %+v", guardian)
	}
}
