package main

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"testing"

	"tortoise-observability/internal/combat"
	"tortoise-observability/internal/model"
)

type fakeLive struct {
	d combat.LiveDelta
	t *combat.LiveTotals
}

func (f fakeLive) LiveSince(string, uint64, string) (combat.LiveDelta, bool) { return f.d, true }

func (f fakeLive) LiveTotals(string) (combat.LiveTotals, bool) {
	if f.t == nil {
		return combat.LiveTotals{}, false
	}
	return *f.t, true
}

func raw(s string) json.RawMessage { return json.RawMessage(s) }

// Every COMBAT_EVENTS kind the 3D view reads maps to its line, on the wall clock.
func TestView3DEventKinds(t *testing.T) {
	cases := []struct {
		in   string
		kind string
		src  string
		dst  string
		amt  uint64
	}{
		{`{"k":"cast","t":1500,"id":"900001","e":3887,"n":"Baron","s":"Veil of Shadow","r":"b","sid":7068,"tg":"11","tn":"Tank"}`, "cast", "900001", "11", 0},
		{`{"k":"interrupt","t":10,"g":12,"n":"Rogue","s":"Kick","tg":"900001","tn":"Baron"}`, "interrupt", "12", "900001", 0},
		{`{"k":"taunt","t":10,"g":11,"n":"Tank","s":"Taunt","tg":"900001","tn":"Baron"}`, "taunt", "11", "900001", 0},
		{`{"k":"death","t":10,"g":13,"n":"Mage","by":"Baron","x":1,"y":2}`, "death", "", "13", 0},
		{`{"k":"hit","t":10,"g":12,"tg":"900001","a":812,"h":0,"c":1,"s":"Sinister Strike","sid":1752,"sc":1,"hn":2}`, "damage", "12", "900001", 812},
		{`{"k":"hit","t":10,"g":14,"tg":"11","a":400,"h":1,"s":"Heal","sc":2}`, "heal", "14", "11", 400},
		{`{"k":"start","t":0}`, "start", "", "", 0},
	}
	for _, c := range cases {
		ev, ok := view3DEvent(raw(c.in), 1_000_000)
		if !ok || ev.Kind != c.kind || ev.Src != c.src || ev.Dst != c.dst || ev.Amount != c.amt || ev.T < 1_000_000 {
			t.Fatalf("%s -> %+v ok=%v", c.in, ev, ok)
		}
	}
	if ev, _ := view3DEvent(raw(`{"k":"hit","t":0,"g":1,"tg":"2","a":5,"c":1,"sc":4}`), 0); !ev.Crit || ev.School != "fire" {
		t.Fatalf("crit/school: %+v", ev)
	}
	if _, ok := view3DEvent(raw(`{"k":"mystery","t":1}`), 0); ok {
		t.Fatal("an unknown kind must be dropped")
	}
	if _, ok := view3DEvent(raw(`not json`), 0); ok {
		t.Fatal("bad json must be dropped")
	}
}

// A bound party in the frame gets its rates, the meter sorted by output, the fight's name and the event tail.
func TestApplyView3DCombat(t *testing.T) {
	frame := model.View3DFrame{State: "live", Units: []model.View3DUnit{{ID: "11", Name: "Tank"}, {ID: "12", Name: "Rogue"}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{
		Commander: "Lead",
		Bots:      []model.CommanderBot{{GUID: 11, Name: "Tank", Role: "tank", Class: "warrior"}, {GUID: 12, Name: "Rogue", Class: "rogue"}},
		Combat:    &model.CommanderCombat{WinS: 10, FightMS: 4000, Bots: []model.CommanderCombatBot{{GUID: 11, DPS: 50}, {GUID: 12, DPS: 300}}},
	}}}
	var events []combat.LiveEvent
	for i := 0; i < view3DEventTail+30; i++ {
		events = append(events, combat.LiveEvent{I: uint64(i), E: raw(`{"k":"hit","t":5,"g":12,"tg":"900001","a":10}`)})
	}
	live := fakeLive{d: combat.LiveDelta{StartMs: 5000, BossName: "Baron Silverlaine", Events: events}}
	applyView3DCombat(&frame, view, live)
	if frame.Meters == nil || len(frame.Meters.Units) != 2 || frame.Meters.Units[0].ID != "12" || frame.Meters.WindowS != 10 {
		t.Fatalf("meters: %+v", frame.Meters)
	}
	if frame.Meters.Units[1].Role != "tank" || frame.Units[1].DPS != 300 {
		t.Fatalf("roles/rates: %+v %+v", frame.Meters.Units, frame.Units)
	}
	if frame.Fight == nil || frame.Fight.Name != "Baron Silverlaine" || frame.Fight.State != "combat" {
		t.Fatalf("fight: %+v", frame.Fight)
	}
	if len(frame.Events) != view3DEventTail {
		t.Fatalf("events: %d, want the %d newest", len(frame.Events), view3DEventTail)
	}
}

// A party that is not in the frame, or not fighting, adds nothing.
func TestApplyView3DCombatNoFight(t *testing.T) {
	frame := model.View3DFrame{State: "live", Units: []model.View3DUnit{{ID: "11"}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{Commander: "Lead", Bots: []model.CommanderBot{{GUID: 11}}}}}
	applyView3DCombat(&frame, view, nil)
	if frame.Meters != nil || frame.Fight != nil || len(frame.Events) != 0 {
		t.Fatalf("no fight: %+v", frame)
	}
}

// The scene route forwards a valid request to the agent dashboard with only map and tiles, and refuses a non-JSON answer.
func TestView3DSceneForward(t *testing.T) {
	var gotQuery string
	agent := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		gotQuery = r.URL.Path + "?" + r.URL.RawQuery
		if r.URL.Query().Get("map") == "666" {
			w.Header().Set("Content-Type", "text/html")
			_, _ = w.Write([]byte("<html>login</html>"))
			return
		}
		w.Header().Set("Content-Type", "application/json")
		_, _ = w.Write([]byte(`{"map":33,"format":"forever","tiles":[]}`))
	}))
	defer agent.Close()
	u, _ := url.Parse(agent.URL)
	h := view3DSceneHandler(u)
	rec := httptest.NewRecorder()
	h(rec, httptest.NewRequest(http.MethodGet, "/api/view3d/scene?map=33&tiles=30:30&evil=1", nil))
	if rec.Code != 200 || !strings.Contains(rec.Body.String(), `"forever"`) || gotQuery != "/api/view3d/scene?map=33&tiles=30%3A30" {
		t.Fatalf("forward: %d %s %s", rec.Code, rec.Body.String(), gotQuery)
	}
	rec = httptest.NewRecorder()
	h(rec, httptest.NewRequest(http.MethodGet, "/api/view3d/scene?map=666&tiles=30:30", nil))
	if rec.Code != http.StatusBadGateway {
		t.Fatalf("html answer must be refused, got %d", rec.Code)
	}
	rec = httptest.NewRecorder()
	h(rec, httptest.NewRequest(http.MethodGet, "/api/view3d/scene?map=33&tiles=99:1", nil))
	if rec.Code != http.StatusBadRequest {
		t.Fatalf("bad tile must be 400 before forwarding, got %d", rec.Code)
	}
}

// A binding whose lead stands on another map than the frame (a bot left behind outside the dungeon) adds none of its mobs.
func TestApplyView3DCommanderDataOtherMap(t *testing.T) {
	frame := model.View3DFrame{State: "live", MapID: 33, Units: []model.View3DUnit{{ID: "11", Name: "Rogue"}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{
		Commander: "Lead", Lead: "Tank",
		Bots: []model.CommanderBot{{GUID: 10, Name: "Tank", Lead: true, MapID: 0}, {GUID: 11, Name: "Rogue", MapID: 33}},
		Mobs: []model.CommanderMob{{ID: "900001", Name: "Innkeeper", Reaction: "h"}},
	}}}
	applyView3DCommanderData(&frame, view)
	if len(frame.Units) != 1 {
		t.Fatalf("mobs of map 0 leaked into the map 33 frame: %+v", frame.Units)
	}
	view.Commanders[0].Bots[0].MapID = 33
	applyView3DCommanderData(&frame, view)
	if len(frame.Units) != 2 || frame.Units[1].Name != "Innkeeper" || !frame.Units[1].ZApprox {
		t.Fatalf("a lead on the frame's map brings its mobs: %+v", frame.Units)
	}
}

// The run of the shown binding rides on the frame with its next steps, for the route drawing.
func TestApplyView3DCommanderDataRun(t *testing.T) {
	frame := model.View3DFrame{State: "live", MapID: 33, Units: []model.View3DUnit{{ID: "11", Name: "Rogue"}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{
		Commander: "Lead", Lead: "Tank",
		Bots: []model.CommanderBot{{GUID: 10, Name: "Tank", Lead: true, MapID: 33}, {GUID: 11, Name: "Rogue", MapID: 33}},
		Run: &model.CommanderRun{Plan: "shadowfang_keep", State: "running", Step: 5, Steps: 314, Kind: "boss",
			PlanSteps: []model.CommanderRunStep{{Index: 5, Kind: "boss", X: -252.1, Y: 2123.1, Radius: 30, Entry: 3914, Name: "Rethilgore"}}},
	}}}
	applyView3DCommanderData(&frame, view)
	if frame.Run == nil || frame.Run.Step != 5 || len(frame.Run.PlanSteps) != 1 || frame.Run.PlanSteps[0].Name != "Rethilgore" || frame.Run.Commander != "Lead" {
		t.Fatalf("run = %+v", frame.Run)
	}
}

func TestView3DRunStepHeights(t *testing.T) {
	const steps = `[{"i":1,"k":"move","x":1,"y":2,"z":-12.5},{"i":2,"k":"move","x":3,"y":4,"z":0},{"i":3,"k":"move","x":5,"y":6}]`
	var run model.CommanderRun
	if err := json.Unmarshal([]byte(`{"plan_steps":`+steps+`}`), &run); err != nil {
		t.Fatal(err)
	}
	got, err := json.Marshal(view3DRun(&run, "Lead").PlanSteps)
	if err != nil || string(got) != steps {
		t.Fatalf("expected negative, zero and absent heights, got %s (%v)", got, err)
	}
}

// Between two combat windows (COMMANDERS carries none) the live fight of the combat store still reaches the frame.
func TestApplyView3DCombatWithoutWindow(t *testing.T) {
	frame := model.View3DFrame{State: "live", Units: []model.View3DUnit{{ID: "11", Name: "Rogue"}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{Commander: "Lead",
		Bots: []model.CommanderBot{{GUID: 11, Name: "Rogue"}}}}}
	live := fakeLive{d: combat.LiveDelta{StartMs: 1000, FightMs: 4200, Summary: combat.FightSummary{Leg: "rethilgore"}}}
	applyView3DCombat(&frame, view, live)
	if frame.Fight == nil || frame.Fight.FightMS != 4200 || frame.Fight.Name != "Rethilgore" {
		t.Fatalf("fight = %+v", frame.Fight)
	}
}

// A hit names the creature by the low 32 bits of its key; the frame's event carries the whole key of the unit drawn.
// A pet is looked up the same way on either side, while the member lookup keeps the meter on the owner.
func TestResolveView3DHitSides(t *testing.T) {
	members := map[string]bool{"4998": true, "4845": true}
	hostiles := map[string]string{"66": "8796093022274", "4998": "8796093027206"}
	pets := map[string]string{"193": "17383894561650114753"}
	out := model.View3DEvent{Kind: "damage", Src: "4998", Dst: "66"}
	resolveView3DHitSides(&out, members, hostiles, pets)
	in := model.View3DEvent{Kind: "damage", Src: "66", Dst: "4845"}
	resolveView3DHitSides(&in, members, hostiles, pets)
	heal := model.View3DEvent{Kind: "heal", Src: "4998", Dst: "4845"}
	resolveView3DHitSides(&heal, members, hostiles, pets)
	petOut := model.View3DEvent{Kind: "damage", Src: "193", Dst: "66"}
	resolveView3DHitSides(&petOut, members, hostiles, pets)
	petIn := model.View3DEvent{Kind: "damage", Src: "66", Dst: "193"}
	resolveView3DHitSides(&petIn, members, hostiles, pets)
	if out.Src != "4998" || out.Dst != "8796093022274" || in.Src != "8796093022274" || in.Dst != "4845" || heal.Dst != "4845" {
		t.Fatalf("out=%+v in=%+v heal=%+v", out, in, heal)
	}
	if petOut.Src != "17383894561650114753" || petOut.Dst != "8796093022274" ||
		petIn.Src != "8796093022274" || petIn.Dst != "17383894561650114753" {
		t.Fatalf("pet out=%+v in=%+v", petOut, petIn)
	}
}

// The frame's pet units are looked up by their low key for targets too, and a pet's hit damage in the fallback meter
// stays on its owner.
func TestView3DPetTargetsAndMeter(t *testing.T) {
	petID := "17383894561650114753"
	frame := model.View3DFrame{Units: []model.View3DUnit{
		{ID: "1", Name: "Warlock", Kind: "party"},
		{ID: petID, Name: "Imp", Kind: "pet", Owner: "1", Summon: "pet"},
		{ID: "9", Name: "Boss", Kind: "hostile", Target: "193", CastInfo: &model.View3DCast{Target: "193"}},
	}, Events: []model.View3DEvent{
		{T: 25000, Kind: "damage", Src: petID, Dst: "9", Amount: 100},
		{T: 26000, Kind: "damage", Src: "9", Dst: petID, Amount: 40},
	}}
	resolveView3DTargets(&frame)
	if frame.Units[2].Target != petID || frame.Units[2].CastInfo.Target != petID {
		t.Fatalf("targets = %q / %q", frame.Units[2].Target, frame.Units[2].CastInfo.Target)
	}
	meters, _ := view3DMetersFromEvents(&frame, 10)
	if len(meters) != 1 || meters[0].ID != "1" || meters[0].DPS != 10 {
		t.Fatalf("pet meter should stay on the owner: %+v", meters)
	}
}

// Without the module's combat window the meters come from the frame's own hit events of the last 10 s.
func TestView3DMetersFromEvents(t *testing.T) {
	frame := model.View3DFrame{Units: []model.View3DUnit{{ID: "1", Name: "Tank", Kind: "party"}, {ID: "2", Name: "Priest", Kind: "agent"},
		{ID: "3", Name: "Idle", Kind: "party"}, {ID: "900", Name: "Worg", Kind: "hostile"}},
		Events: []model.View3DEvent{
			{T: 1000, Kind: "damage", Src: "1", Dst: "900", Amount: 999},  // older than the window
			{T: 20000, Kind: "damage", Src: "1", Dst: "900", Amount: 300}, // counted
			{T: 25000, Kind: "damage", Src: "900", Dst: "1", Amount: 50},  // taken, not done
			{T: 30000, Kind: "heal", Src: "2", Dst: "1", Amount: 200},
		}}
	meters, win := view3DMetersFromEvents(&frame, 10)
	if win != 10 || len(meters) != 3 {
		t.Fatalf("meters = %+v (window %d)", meters, win)
	}
	for _, m := range meters {
		if (m.ID == "1" && m.DPS != 30) || (m.ID == "2" && m.HPS != 20) || (m.ID == "3" && (m.DPS != 0 || m.HPS != 0)) {
			t.Fatalf("meters = %+v", meters)
		}
	}
	if frame.Units[0].DPS != 30 {
		t.Fatalf("unit dps = %v", frame.Units[0].DPS)
	}
}

// A creature's target given as a player's whole key becomes the player's frame id; a slug becomes a title.
func TestResolveView3DTargets(t *testing.T) {
	frame := model.View3DFrame{Units: []model.View3DUnit{{ID: "4998", Kind: "party"},
		{ID: "8796093022294", Kind: "hostile", Target: "2199023260550", CastInfo: &model.View3DCast{Target: "2199023260550"}}}}
	resolveView3DTargets(&frame)
	if frame.Units[1].Target != "4998" || frame.Units[1].CastInfo.Target != "4998" {
		t.Fatalf("target = %q / %q", frame.Units[1].Target, frame.Units[1].CastInfo.Target)
	}
	if got := view3DPrettyName("razorclaw_the_butcher"); got != "Razorclaw the Butcher" {
		t.Fatalf("pretty = %q", got)
	}
}

// The whole-fight meter keeps the party's rows of the running totals, named from the frame, rates over the fight.
func TestApplyView3DCombatFightMeter(t *testing.T) {
	frame := model.View3DFrame{State: "live", Units: []model.View3DUnit{{ID: "11", Name: "Rogue", Kind: "party", Class: "Rogue"},
		{ID: "12", Name: "Tank", Kind: "party"}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{Commander: "Lead",
		Bots: []model.CommanderBot{{GUID: 11, Name: "Rogue"}, {GUID: 12, Name: "Tank"}}}}}
	tot := combat.LiveTotals{Key: "k1", Units: []combat.LiveUnitTotal{
		{ID: "11", Damage: 2000, DmgSpells: []combat.LiveSpellTotal{{Spell: "Sinister Strike", School: 1, Amount: 2000, Hits: 10, Crits: 2}}},
		{ID: "12", Damage: 500, Taken: 900},
		{ID: "66", Damage: 900, Taken: 2500}, // a creature: not in the party meter
	}}
	live := fakeLive{d: combat.LiveDelta{Key: "k1", FightMs: 20000}, t: &tot}
	applyView3DCombat(&frame, view, live)
	if frame.Meters == nil || frame.Meters.Fight == nil {
		t.Fatalf("meters = %+v", frame.Meters)
	}
	f := frame.Meters.Fight
	if len(f.Units) != 2 || f.Units[0].Name != "Rogue" || f.Units[0].DPS != 100 || f.Units[1].Taken != 900 ||
		f.Units[0].DmgSpells[0].School != "physical" || f.Units[0].DmgSpells[0].Crits != 2 {
		t.Fatalf("fight meter = %+v", f)
	}
}

// Every bound member gets a whole-fight meter row, including those with zero done, so the viewer can show them consistently.
func TestApplyView3DCombatFightMeterZeroMembers(t *testing.T) {
	frame := model.View3DFrame{State: "live", Units: []model.View3DUnit{
		{ID: "11", Name: "Rogue", Kind: "party", Role: "dps"},
		{ID: "12", Name: "Tank", Kind: "party", Role: "tank"},
		{ID: "13", Name: "Idle", Kind: "party", Role: "heal"},
		{ID: "14", Name: "Commander", Kind: "agent"},
	}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{Commander: "Commander", CommanderGUID: 14,
		Bots: []model.CommanderBot{{GUID: 11, Name: "Rogue"}, {GUID: 12, Name: "Tank"}, {GUID: 13, Name: "Idle"}}}}}
	tot := combat.LiveTotals{Key: "k1", FightMs: 10000, Units: []combat.LiveUnitTotal{{ID: "11", Damage: 1000}}}
	live := fakeLive{d: combat.LiveDelta{Key: "k1", FightMs: 10000}, t: &tot}
	applyView3DCombat(&frame, view, live)
	f := frame.Meters.Fight
	if f == nil || len(f.Units) != 4 {
		t.Fatalf("fight meter must include every member: %+v", f)
	}
	byID := map[string]model.View3DFightMeterUnit{}
	for _, u := range f.Units {
		byID[u.ID] = u
	}
	if byID["11"].DPS != 100 || byID["12"].Name != "Tank" || byID["12"].Role != "tank" ||
		byID["13"].Name != "Idle" || byID["13"].Damage != 0 || byID["14"].Name != "Commander" || byID["14"].Damage != 0 {
		t.Fatalf("zero-member rows = %+v", f.Units)
	}
}

// The frame's fight name follows the header's current pull (engaged boss or trash pack lead), not a stale plan leg.
func TestApplyView3DCombatTrashFightName(t *testing.T) {
	frame := model.View3DFrame{State: "live", Units: []model.View3DUnit{{ID: "11", Name: "Rogue", Kind: "party"}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{Commander: "Lead",
		Bots: []model.CommanderBot{{GUID: 11, Name: "Rogue"}}}}}
	live := fakeLive{d: combat.LiveDelta{StartMs: 1000, BossName: "Son of Arugal",
		Summary: combat.FightSummary{Leg: "wolf_master_nandos"}}}
	applyView3DCombat(&frame, view, live)
	if frame.Fight == nil || frame.Fight.Name != "Son of Arugal" {
		t.Fatalf("trash pack fight name = %+v", frame.Fight)
	}
}

// The whole-fight meter keeps a pet's damage on its owner's row, while the log names the pet itself.
func TestApplyView3DCombatFightMeterPetOwner(t *testing.T) {
	petID := "17383894561650114753"
	frame := model.View3DFrame{State: "live", Units: []model.View3DUnit{
		{ID: "11", Name: "Warlock", Kind: "party", Class: "warlock"},
		{ID: petID, Name: "Imp", Kind: "pet", Owner: "11", Summon: "pet", Class: "warlock"},
	}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{Commander: "Lead",
		Bots: []model.CommanderBot{{GUID: 11, Name: "Warlock", Class: "warlock"}}}}}
	tot := combat.LiveTotals{Key: "k1", FightMs: 20000, Units: []combat.LiveUnitTotal{
		{ID: "11", Damage: 2000, DmgSpells: []combat.LiveSpellTotal{{Spell: "Shadow Bolt", School: 32, Amount: 2000, Hits: 5}}},
		{ID: "193", Damage: 500, Taken: 100, DmgSpells: []combat.LiveSpellTotal{{Spell: "Firebolt", School: 4, Amount: 500, Hits: 10}}},
	}}
	live := fakeLive{d: combat.LiveDelta{Key: "k1", FightMs: 20000}, t: &tot}
	applyView3DCombat(&frame, view, live)
	if frame.Meters == nil || frame.Meters.Fight == nil || len(frame.Meters.Fight.Units) != 1 {
		t.Fatalf("meters = %+v", frame.Meters)
	}
	row := frame.Meters.Fight.Units[0]
	if row.ID != "11" || row.Damage != 2500 || row.Taken != 100 || row.DPS != 125 ||
		len(row.DmgSpells) != 2 || row.DmgSpells[0].Spell == "" {
		t.Fatalf("pet totals not merged onto the owner: %+v", row)
	}
}

// The collision geometry request is checked and forwarded with its gzip body untouched; without an agent it is a 404.
func TestView3DVmapForward(t *testing.T) {
	var gotQuery, gotAE string
	agent := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		gotQuery, gotAE = r.URL.RequestURI(), r.Header.Get("Accept-Encoding")
		w.Header().Set("Content-Type", "application/json")
		w.Header().Set("Content-Encoding", "gzip")
		_, _ = w.Write([]byte("GZ"))
	}))
	defer agent.Close()
	u, _ := url.Parse(agent.URL)
	h := view3DVmapHandler(u)
	rec := httptest.NewRecorder()
	req := httptest.NewRequest(http.MethodGet, "/api/view3d/vmap?map=33&bbox=-300,2000,-100,2200&x=1", nil)
	req.Header.Set("Accept-Encoding", "gzip, br")
	h(rec, req)
	if rec.Code != 200 || rec.Body.String() != "GZ" || rec.Header().Get("Content-Encoding") != "gzip" || gotAE != "gzip" ||
		gotQuery != "/api/view3d/vmap?bbox=-300%2C2000%2C-100%2C2200&map=33" {
		t.Fatalf("code=%d body=%q ce=%q ae=%q query=%q", rec.Code, rec.Body.String(), rec.Header().Get("Content-Encoding"), gotAE, gotQuery)
	}
	for _, bad := range []string{"/api/view3d/vmap", "/api/view3d/vmap?map=x", "/api/view3d/vmap?map=33&bbox=1,2,3"} {
		rec = httptest.NewRecorder()
		h(rec, httptest.NewRequest(http.MethodGet, bad, nil))
		if rec.Code != 400 {
			t.Fatalf("%s: code %d", bad, rec.Code)
		}
	}
	rec = httptest.NewRecorder()
	view3DVmapHandler(nil)(rec, httptest.NewRequest(http.MethodGet, "/api/view3d/vmap?map=33", nil))
	if rec.Code != 404 {
		t.Fatalf("no agent: code %d", rec.Code)
	}
}

// Between fights the meter shows the last fight's totals, marked ended.
func TestApplyView3DCombatLastFightMeter(t *testing.T) {
	frame := model.View3DFrame{State: "live", Units: []model.View3DUnit{{ID: "11", Name: "Rogue", Kind: "party"}}}
	view := model.CommandersView{Commanders: []model.CommanderBinding{{Commander: "Lead",
		Bots: []model.CommanderBot{{GUID: 11, Name: "Rogue"}}}}}
	tot := combat.LiveTotals{Ended: true, Name: "razorclaw_the_butcher", FightMs: 10000,
		Units: []combat.LiveUnitTotal{{ID: "11", Damage: 1000}}}
	applyView3DCombat(&frame, view, noLive{t: tot})
	f := frame.Meters.Fight
	if f == nil || f.State != "ended" || f.Name != "Razorclaw the Butcher" || f.Units[0].DPS != 100 || frame.Fight != nil {
		t.Fatalf("meter = %+v fight = %+v", f, frame.Fight)
	}
}

type noLive struct{ t combat.LiveTotals }

func (noLive) LiveSince(string, uint64, string) (combat.LiveDelta, bool) {
	return combat.LiveDelta{}, false
}
func (n noLive) LiveTotals(string) (combat.LiveTotals, bool) { return n.t, true }
