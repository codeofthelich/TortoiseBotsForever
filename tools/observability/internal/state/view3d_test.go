package state

import (
	"encoding/json"
	"strings"
	"testing"
	"time"

	"tortoise-observability/internal/model"
)

func view3dBot(guid uint32, name string, mapID, instance uint32, x, y float64) model.BotSnapshot {
	b := mapBot(guid, name, mapID, instance)
	b.X, b.Y, b.Z, b.O = x, y, 12, 1.5
	b.Power, b.MaxPower, b.PowerType = 40, 100, "mana"
	b.Target, b.Surname, b.Class, b.Level = "Healer", "the Brave", "warrior", 60
	return b
}

func TestView3DFrameFiltersAndFocus(t *testing.T) {
	c := newClock()
	s := newTestStore(c)
	s.SetCharacterLook(map[uint32]uint8{1: 1, 2: 2, 3: 1, 9: 5}, map[uint32]uint8{1: 0, 2: 1}) // alliance/horde races, one female
	tank := view3dBot(1, "Tank", 70, 5, 0, 0)
	tank.Target = "Orc the Brave"
	publishRoster(s, 1,
		tank,
		view3dBot(2, "Orc", 70, 5, 10, 0),
		view3dBot(3, "Ally", 70, 6, 0, 0), // another copy
		view3dBot(4, "OtherMap", 71, 5, 0, 0),
		view3dBot(9, "Dead", 70, 5, 20, 0),
	)

	frame := s.View3DFrame(70, 5, 2, MaxView3DUnits)
	if frame.State != "live" || frame.Total != 3 || frame.Shown != 3 {
		t.Fatalf("frame: %+v", frame)
	}
	if frame.Focus != "2" || frame.Agent != "" {
		t.Fatalf("focus: %+v", frame)
	}
	byID := map[string]model.View3DUnit{}
	for _, u := range frame.Units {
		byID[u.ID] = u
	}
	if byID["1"].Kind != "party" || byID["1"].Faction != "alliance" {
		t.Errorf("alliance bot: %+v", byID["1"])
	}
	if byID["2"].Kind != "agent" || byID["2"].Faction != "horde" {
		t.Errorf("focus bot must be the agent, not its faction kind: %+v", byID["2"])
	}
	if byID["9"].Kind != "hostile" || byID["9"].Faction != "horde" {
		t.Errorf("undead bot: %+v", byID["9"])
	}
	if byID["1"].Target != "2" {
		t.Errorf("a target that is in the frame must be its id, got %q", byID["1"].Target)
	}
	if byID["1"].Power != 40 || byID["1"].MaxPower != 100 || byID["1"].PowerType != "mana" {
		t.Errorf("power: %+v", byID["1"])
	}
	if byID["1"].Race == nil || *byID["1"].Race != 1 || byID["1"].Gender == nil || *byID["1"].Gender != 0 ||
		byID["2"].Gender == nil || *byID["2"].Gender != 1 || byID["1"].Action != "idle" {
		t.Errorf("look/action: %+v", byID["1"])
	}
	if byID["1"].Name != "Tank the Brave" || byID["1"].Level != 60 || byID["1"].Class != "warrior" {
		t.Errorf("card fields: %+v", byID["1"])
	}
}

// Roles reach the frame from the roster; a real player (the bound commander) has no role and says so explicitly,
// and an unknown role word is not guessed into dps.
func TestView3DFrameRoles(t *testing.T) {
	c := newClock()
	s := newTestStore(c)
	player := view3dBot(1, "Player", 70, 0, 0, 0)
	player.Player, player.Role = true, "tank"
	tank := view3dBot(2, "Tank", 70, 0, 1, 0)
	tank.Role = "tank"
	healer := view3dBot(3, "Healer", 70, 0, 2, 0)
	healer.Role = "healer"
	dps := view3dBot(4, "Dps", 70, 0, 3, 0)
	dps.Role = "dps"
	unknown := view3dBot(5, "Unknown", 70, 0, 4, 0)
	unknown.Role = "warrior"
	publishRoster(s, 1, player, tank, healer, dps, unknown)
	frame := s.View3DFrame(70, 0, 1, MaxView3DUnits)
	byID := map[string]model.View3DUnit{}
	for _, u := range frame.Units {
		byID[u.ID] = u
	}
	if byID["1"].Role != "" || byID["2"].Role != "tank" || byID["3"].Role != "heal" || byID["4"].Role != "dps" || byID["5"].Role != "" {
		t.Fatalf("roles = %q %q %q %q %q", byID["1"].Role, byID["2"].Role, byID["3"].Role, byID["4"].Role, byID["5"].Role)
	}
	out, err := json.Marshal(byID["1"])
	if err != nil || !strings.Contains(string(out), `"role":""`) {
		t.Fatalf("an unknown role must be an explicit empty string: %s (%v)", out, err)
	}
}

func TestView3DFrameNearestCap(t *testing.T) {
	c := newClock()
	s := newTestStore(c)
	bots := []model.BotSnapshot{
		view3dBot(1, "Focus", 0, 0, 0, 0),
		view3dBot(2, "Near", 0, 0, 1, 0),
		view3dBot(3, "Far", 0, 0, 100, 0),
		view3dBot(4, "Farther", 0, 0, 500, 0),
	}
	publishRoster(s, 1, bots...)

	frame := s.View3DFrame(0, 0, 1, 2)
	if frame.Total != 4 || frame.Shown != 2 || len(frame.Units) != 2 {
		t.Fatalf("cap: %+v", frame)
	}
	if frame.Units[0].ID != "1" || frame.Units[1].ID != "2" {
		t.Fatalf("nearest first: %+v", frame.Units)
	}
	if !strings.Contains(frame.Note, "nearest 2 of 4") {
		t.Errorf("note: %q", frame.Note)
	}
}

// An unknown focus guid falls back to the lowest guid so the set stays put
// between polls instead of jumping when the followed bot leaves the map.
func TestView3DFrameFocusFallback(t *testing.T) {
	c := newClock()
	s := newTestStore(c)
	publishRoster(s, 1, view3dBot(8, "Eight", 0, 0, 0, 0), view3dBot(3, "Three", 0, 0, 5, 0))

	frame := s.View3DFrame(0, 0, 99, MaxView3DUnits)
	if frame.Focus != "3" || frame.Units[0].ID != "3" || frame.Units[0].Kind != "agent" {
		t.Fatalf("fallback focus: %+v", frame)
	}
}

func TestView3DFrameFreshness(t *testing.T) {
	c := newClock()
	s := newTestStore(c)

	waiting := s.View3DFrame(0, 0, 0, MaxView3DUnits)
	if waiting.State != "waiting" || waiting.Units == nil || len(waiting.Units) != 0 {
		t.Fatalf("empty store: %+v", waiting)
	}

	publishRoster(s, 1, view3dBot(1, "One", 0, 0, 0, 0))
	live := s.View3DFrame(0, 0, 0, MaxView3DUnits)
	if live.State != "live" || live.At == "" || live.Seq != 1 || live.AgeMs != 0 || live.Total != 1 {
		t.Fatalf("live frame: %+v", live)
	}

	c.Advance(9 * time.Second)
	stale := s.View3DFrame(0, 0, 0, MaxView3DUnits)
	if stale.State != "no-serve" || !strings.HasPrefix(stale.Reason, "the roster is stale") {
		t.Fatalf("stale frame: %+v", stale)
	}
}

func TestView3DSlots(t *testing.T) {
	c := newClock()
	s := newTestStore(c)
	publishRoster(s, 1,
		mapBot(1, "A", 70, 5),
		mapBot(2, "B", 70, 5),
		mapBot(3, "C", 70, 6),
		mapBot(4, "D", 0, 0),
	)
	slots := s.View3DSlots()
	if len(slots) != 3 {
		t.Fatalf("slots: %+v", slots)
	}
	if slots[0].MapID != 0 || slots[0].Instance != 0 || slots[0].Count != 1 {
		t.Errorf("open world: %+v", slots[0])
	}
	if slots[1].MapID != 70 || slots[1].Instance != 5 || slots[1].Count != 2 {
		t.Errorf("copy 5: %+v", slots[1])
	}
	if slots[2].MapID != 70 || slots[2].Instance != 6 || slots[2].Count != 1 {
		t.Errorf("copy 6: %+v", slots[2])
	}
}

// The wire names are the viewer's contract; a rename must fail here.
func TestView3DFrameJSONShape(t *testing.T) {
	c := newClock()
	s := newTestStore(c)
	s.SetCharacterLook(map[uint32]uint8{1: 1}, map[uint32]uint8{1: 0})
	publishRoster(s, 1, view3dBot(1, "One", 0, 0, 0, 0))
	frame := s.View3DFrame(0, 0, 0, MaxView3DUnits)
	raw, err := json.Marshal(frame)
	if err != nil {
		t.Fatal(err)
	}
	var doc map[string]json.RawMessage
	if err := json.Unmarshal(raw, &doc); err != nil {
		t.Fatal(err)
	}
	for _, key := range []string{"mode", "state", "map", "units", "total", "shown", "seq", "age_ms"} {
		if _, ok := doc[key]; !ok {
			t.Errorf("missing %q", key)
		}
	}
	var units []map[string]json.RawMessage
	if err := json.Unmarshal(doc["units"], &units); err != nil || len(units) != 1 {
		t.Fatalf("units: %v %v", err, units)
	}
	for _, key := range []string{"id", "name", "kind", "x", "y", "z", "facing", "hp", "max_hp", "power", "max_power", "race", "gender"} {
		if _, ok := units[0][key]; !ok {
			t.Errorf("unit missing %q", key)
		}
	}
	if _, ok := units[0]["display_id"]; ok {
		t.Error("a character unit must not carry display_id")
	}
}

// Players and bots carry the character race/gender the viewer draws the race model from, and never a
// creature display id; the display id belongs to NPC/mob units only.
func TestView3DFrameCarriesCharacterLook(t *testing.T) {
	c := newClock()
	s := newTestStore(c)
	s.SetCharacterLook(map[uint32]uint8{1: 1, 2: 6}, map[uint32]uint8{1: 0, 2: 1})
	player := view3dBot(1, "Human", 70, 5, 0, 0)
	player.Player = true
	bot := view3dBot(2, "Tauren", 70, 5, 5, 0)
	publishRoster(s, 1, player, bot)

	frame := s.View3DFrame(70, 5, 0, MaxView3DUnits)
	if len(frame.Units) != 2 {
		t.Fatalf("units: %+v", frame.Units)
	}
	for _, u := range frame.Units {
		if u.Race == nil || u.Gender == nil {
			t.Errorf("%s has no race/gender", u.Name)
		}
		if u.DisplayID != 0 {
			t.Errorf("%s carried a creature display id", u.Name)
		}
	}
	if *frame.Units[0].Race != 1 || *frame.Units[0].Gender != 0 || *frame.Units[1].Race != 6 || *frame.Units[1].Gender != 1 {
		t.Errorf("race/gender: %+v", frame.Units)
	}
}

// Every character unit carries the spec the viewer builds a dressed model
// from: the module's reported look when it has one, the character sweep's
// race/gender otherwise, and the equipped display items from the armory sweep.
func TestView3DFrameCarriesAppearance(t *testing.T) {
	c := newClock()
	s := newTestStore(c)
	s.SetCharacterLook(map[uint32]uint8{1: 1, 2: 6}, map[uint32]uint8{1: 0, 2: 1})
	s.ApplyAppearance(0, []model.CharacterAppearance{{
		GUID: 1, Race: 1, Gender: 0, Class: 1,
		Customizations: []model.AppearanceCustomization{{OptionID: 9020, ChoiceID: 60771}},
	}})
	s.SetAppearanceItems(map[uint32][]model.View3DItem{
		1: {{Slot: 1, DisplayID: 500}, {Slot: 21, DisplayID: 900}},
		2: {{Slot: 5, DisplayID: 700}},
	})
	reported := view3dBot(1, "Human", 70, 5, 0, 0)
	swept := view3dBot(2, "Tauren", 70, 5, 5, 0)
	unknown := view3dBot(3, "New", 70, 5, 10, 0) // no race yet: no body to build
	publishRoster(s, 1, reported, swept, unknown)

	frame := s.View3DFrame(70, 5, 0, MaxView3DUnits)
	byID := map[string]model.View3DUnit{}
	for _, u := range frame.Units {
		byID[u.ID] = u
	}

	app := byID["1"].Appearance
	if app == nil {
		t.Fatalf("reported character has no appearance: %+v", byID["1"])
	}
	if app.Race != 1 || app.Gender != 0 || app.Class != 1 {
		t.Errorf("reported look: %+v", app)
	}
	if len(app.Customizations) != 1 || app.Customizations[0].OptionID != 9020 || app.Customizations[0].ChoiceID != 60771 {
		t.Errorf("customizations: %+v", app.Customizations)
	}
	if len(app.Items) != 2 || app.Items[0] != (model.View3DItem{Slot: 1, DisplayID: 500}) {
		t.Errorf("items: %+v", app.Items)
	}
	if byID["1"].Race == nil || *byID["1"].Race != 1 || byID["1"].Gender == nil || *byID["1"].Gender != 0 {
		t.Errorf("unit race/gender must follow the reported look: %+v", byID["1"])
	}

	sweptApp := byID["2"].Appearance
	if sweptApp == nil || sweptApp.Race != 6 || sweptApp.Gender != 1 || sweptApp.Class != 0 {
		t.Fatalf("swept character appearance: %+v", sweptApp)
	}
	if sweptApp.Customizations == nil || len(sweptApp.Customizations) != 0 {
		t.Errorf("an unreported look must carry an empty (not null) customization list: %+v", sweptApp.Customizations)
	}
	if len(sweptApp.Items) != 1 || sweptApp.Items[0].DisplayID != 700 {
		t.Errorf("swept items: %+v", sweptApp.Items)
	}

	if byID["3"].Appearance != nil {
		t.Errorf("a character the sweep has not seen has no race to draw: %+v", byID["3"].Appearance)
	}

	// The wire names are the exporter's contract.
	raw, err := json.Marshal(app)
	if err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{`"race":1`, `"gender":0`, `"class":1`, `"optionId":9020`, `"choiceId":60771`, `"slot":1`, `"displayId":500`} {
		if !strings.Contains(string(raw), want) {
			t.Errorf("spec JSON %s lacks %s", raw, want)
		}
	}
}
