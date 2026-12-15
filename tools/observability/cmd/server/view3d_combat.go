package main

import (
	"encoding/json"
	"sort"
	"strconv"

	"tortoise-observability/internal/combat"
	"tortoise-observability/internal/model"
)

// view3DEventTail bounds the fight events one live 3D frame carries: the newest
// ones. The component polls about every second and de-duplicates, so a short
// tail is enough to see every line while it stays small on the wire.
const view3DEventTail = 120

// view3DLiveSource is what the combat store gives the 3D frame: the commander's
// live fight row with its newest events. An interface keeps the frame builder
// testable without a datagram stream.
type view3DLiveSource interface {
	LiveSince(commander string, since uint64, key string) (combat.LiveDelta, bool)
}

// view3DRawEvent is the union of the COMBAT_EVENTS event keys the 3D view
// reads (runtime/CombatMonitorPolicy.h writes them). Unknown keys are ignored.
type view3DRawEvent struct {
	K   string          `json:"k"`
	T   int64           `json:"t"`
	G   json.RawMessage `json:"g"`
	ID  string          `json:"id"`
	N   string          `json:"n"`
	S   string          `json:"s"`
	SID uint32          `json:"sid"`
	TG  string          `json:"tg"`
	TN  string          `json:"tn"`
	By  string          `json:"by"`
	O   string          `json:"o"`
	A   uint64          `json:"a"`
	H   int             `json:"h"`
	C   int             `json:"c"`
	SC  uint32          `json:"sc"`
	HN  uint32          `json:"hn"`
	R   string          `json:"r"`
}

// rawGUID reads a guid sent as a number or a decimal string.
func rawGUID(raw json.RawMessage) string {
	if len(raw) == 0 {
		return ""
	}
	var s string
	if json.Unmarshal(raw, &s) == nil {
		return s
	}
	var n uint64
	if json.Unmarshal(raw, &n) == nil && n != 0 {
		return strconv.FormatUint(n, 10)
	}
	return ""
}

// schoolName names the first school of a spell school mask, as the component
// colours them.
func schoolName(mask uint32) string {
	switch {
	case mask == 0:
		return ""
	case mask&0x01 != 0 && mask == 1:
		return "physical"
	case mask&0x04 != 0:
		return "fire"
	case mask&0x10 != 0:
		return "frost"
	case mask&0x08 != 0:
		return "nature"
	case mask&0x20 != 0:
		return "shadow"
	case mask&0x40 != 0:
		return "arcane"
	case mask&0x02 != 0:
		return "holy"
	}
	return "physical"
}

// view3DEvent turns one COMBAT_EVENTS event into the component's event line.
// startMs is the fight's start, unix ms; the module's t is ms since it.
func view3DEvent(raw json.RawMessage, startMs int64) (model.View3DEvent, bool) {
	var e view3DRawEvent
	if json.Unmarshal(raw, &e) != nil || e.K == "" {
		return model.View3DEvent{}, false
	}
	ev := model.View3DEvent{T: startMs + e.T, Kind: e.K}
	switch e.K {
	case "start":
		ev.Text = "Fight started"
	case "end":
		ev.Text = "Fight ended: " + e.O
		ev.T = startMs + e.T
	case "engage":
		ev.Text = "Engaged " + e.N
	case "death":
		ev.Dst = rawGUID(e.G)
		ev.Text = e.N + " died"
		if e.By != "" {
			ev.Text += " (" + e.By + ")"
		}
	case "taunt", "interrupt":
		ev.Src = rawGUID(e.G)
		ev.Dst = e.TG
		ev.Spell = e.S
		verb := " interrupted "
		if e.K == "taunt" {
			verb = " taunted "
		}
		ev.Text = e.N + verb + e.TN
		if e.S != "" {
			ev.Text += " (" + e.S + ")"
		}
	case "cast":
		ev.Src = e.ID
		ev.Dst = e.TG
		ev.Spell = e.S
		ev.SpellID = e.SID
		ev.Text = e.N + " casts " + e.S
		if e.TN != "" {
			ev.Text += " on " + e.TN
		}
	case "hit":
		ev.Src = rawGUID(e.G)
		ev.Dst = e.TG
		ev.Spell = e.S
		ev.SpellID = e.SID
		ev.Amount = e.A
		ev.Crit = e.C != 0
		ev.School = schoolName(e.SC)
		ev.Hits = e.HN
		if e.H != 0 {
			ev.Kind = "heal"
		} else {
			ev.Kind = "damage"
		}
	default:
		return model.View3DEvent{}, false
	}
	return ev, true
}

// applyView3DCombat adds the live fight of the bound parties in the frame: the
// rates of each bot (on its unit and in the meter), the newest fight events and
// the fight's name. A frame with no fighting party in it is left as it is.
func applyView3DCombat(frame *model.View3DFrame, view model.CommandersView, live view3DLiveSource) {
	if frame.State != "live" || len(view.Commanders) == 0 {
		return
	}
	index := make(map[string]int, len(frame.Units))
	for i, u := range frame.Units {
		index[u.ID] = i
	}
	// The module's hit rows name a creature by the low 32 bits of its key, the frame by the whole key: index the
	// frame's hostiles by those bits so a hit lands on the unit drawn.
	hostiles := make(map[string]string)
	for _, u := range frame.Units {
		if u.Kind != "hostile" && u.Kind != "neutral" {
			continue
		}
		if key, err := strconv.ParseUint(u.ID, 10, 64); err == nil {
			hostiles[strconv.FormatUint(key&0xffffffff, 10)] = u.ID
		}
	}
	var meters []model.View3DMeterUnit
	window := uint32(0)
	for _, binding := range view.Commanders {
		inFrame := false
		for _, bot := range binding.Bots {
			if _, ok := index[strconv.FormatUint(uint64(bot.GUID), 10)]; ok {
				inFrame = true
				break
			}
		}
		if !inFrame {
			continue
		}
		// The combat window rides COMMANDERS only while the group fights; the live fight of the combat store (the
		// COMBAT_EVENTS stream) does not depend on it, so a frame between two windows still gets its events.
		combat := binding.Combat
		if combat == nil {
			combat = &model.CommanderCombat{}
		}
		if combat.WinS > window {
			window = combat.WinS
		}
		names := make(map[uint32]model.CommanderBot, len(binding.Bots))
		for _, bot := range binding.Bots {
			names[bot.GUID] = bot
		}
		for _, cb := range combat.Bots {
			id := strconv.FormatUint(uint64(cb.GUID), 10)
			row := model.View3DMeterUnit{ID: id, DPS: float64(cb.DPS), HPS: float64(cb.HPS), Casts: cb.Casts}
			if bot, ok := names[cb.GUID]; ok {
				row.Name, row.Class, row.Role = bot.Name, bot.Class, view3DRole(bot.Role)
			}
			if i, ok := index[id]; ok {
				frame.Units[i].DPS, frame.Units[i].HPS = row.DPS, row.HPS
				if row.Name == "" {
					row.Name, row.Class = frame.Units[i].Name, frame.Units[i].Class
				}
			}
			meters = append(meters, row)
		}
		if live == nil {
			continue
		}
		delta, ok := live.LiveSince(binding.Commander, 0, "")
		if !ok {
			continue
		}
		fight := &model.View3DFight{Name: delta.BossName, StartedMS: delta.StartMs, FightMS: combat.FightMS,
			State: "combat", Commander: binding.Commander}
		if fight.FightMS == 0 {
			fight.FightMS = delta.FightMs
		}
		if fight.Name == "" {
			fight.Name = delta.Summary.BossName
		}
		if fight.Name == "" && delta.Summary.Leg != "" {
			fight.Name = delta.Summary.Leg
		}
		if frame.Fight == nil {
			frame.Fight = fight
		}
		events := delta.Events
		if len(events) > view3DEventTail {
			events = events[len(events)-view3DEventTail:]
		}
		members := map[string]bool{strconv.FormatUint(uint64(binding.CommanderGUID), 10): binding.CommanderGUID != 0}
		for _, bot := range binding.Bots {
			members[strconv.FormatUint(uint64(bot.GUID), 10)] = true
		}
		for _, le := range events {
			if ev, ok := view3DEvent(le.E, delta.StartMs); ok {
				resolveView3DHitSides(&ev, members, hostiles)
				frame.Events = append(frame.Events, ev)
			}
		}
	}
	if len(meters) > 0 {
		sort.SliceStable(meters, func(i, j int) bool {
			return meters[i].DPS+meters[i].HPS > meters[j].DPS+meters[j].HPS
		})
		frame.Meters = &model.View3DMeters{WindowS: window, Units: meters}
	}
	sort.SliceStable(frame.Events, func(i, j int) bool { return frame.Events[i].T < frame.Events[j].T })
}

// resolveView3DHitSides puts the frame's ids on a damage or heal event: a member side keeps the player guid, the other
// side of a damage row is a creature and gets its whole key (a heal goes member to member and is left alone).
func resolveView3DHitSides(ev *model.View3DEvent, members map[string]bool, hostiles map[string]string) {
	if ev.Kind != "damage" {
		return
	}
	switch {
	case members[ev.Src] && !members[ev.Dst]:
		if id, ok := hostiles[ev.Dst]; ok {
			ev.Dst = id
		}
	case members[ev.Dst] && !members[ev.Src]:
		if id, ok := hostiles[ev.Src]; ok {
			ev.Src = id
		}
	}
}

// view3DRole maps the module's role words onto the component's three.
func view3DRole(role string) string {
	switch role {
	case "tank":
		return "tank"
	case "healer", "heal":
		return "heal"
	case "":
		return ""
	}
	return "dps"
}
