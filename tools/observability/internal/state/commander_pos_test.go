package state

import (
	"testing"

	"tortoise-observability/internal/model"
)

// posCommanders is one COMMANDERS report with one binding, one bot (guid 7)
// and one mob ("100"), so a position datagram has something to merge into.
func posCommanders(session, tsMs int64) *model.CommandersPayload {
	p := commandersPayload(uint64(session), tsMs/1000, "Zfmagea")
	p.TSMs = tsMs
	p.Commanders[0].MobsMap = 209
	p.Commanders[0].Bots = []model.CommanderBot{{Name: "Lead", GUID: 7, Lead: true, MapID: 209, X: 1, Y: 2, HP: 10, MaxHP: 20, Alive: true}}
	reportZ := 8.5
	p.Commanders[0].Mobs = []model.CommanderMob{{ID: "100", Name: "Wolf", HP: 90, X: 5, Y: 6, Z: &reportZ, Reaction: "h"}}
	p.Commanders[0].Owned = []model.CommanderOwned{{ID: "200", Owner: 7, Entry: 416, Name: "Imp", Kind: "p", HP: 80, X: 1, Y: 2, Z: 3, O: 0.5}}
	return p
}

func posPayload(session, tsMs int64) *model.CommanderPosPayload {
	posZ := 9.5
	return &model.CommanderPosPayload{
		V: 12, FMT: 1, Session: uint64(session), TSMs: tsMs, Type: "COMMANDER_POS", Commander: "Zfmagea",
		Combat: true,
		Bots:   []model.PosBot{{G: 7, M: 209, X: 9, Y: 8, Z: 1, O: 2, HP: 5, MHP: 20, A: 1}},
		Mobs:   []model.PosMob{{ID: "100", X: 6, Y: 7, Z: &posZ, HP: 50, V: "7"}},
		Owned:  []model.PosOwned{{ID: "200", X: 4, Y: 5, Z: 6, O: 1.5, HP: 70}},
	}
}

func TestPosMergesByGuid(t *testing.T) {
	s := newTestStore(newClock())
	if !s.ApplyCommanders(posCommanders(5, 5000)) {
		t.Fatal("COMMANDERS refused")
	}
	frame, ok := s.ApplyCommanderPos(posPayload(5, 6000))
	if !ok {
		t.Fatal("pos refused")
	}
	if frame.Commander != "Zfmagea" || frame.TSMs != 6000 || !frame.Combat || len(frame.Bots) != 1 || len(frame.Mobs) != 1 || len(frame.Owned) != 1 {
		t.Fatalf("frame: %+v", frame)
	}
	v := s.Commanders()
	b := v.Commanders[0].Bots[0]
	if b.X != 9 || b.Y != 8 || b.Z != 1 || b.HP != 5 || b.MaxHP != 20 || !b.Alive || b.MapID != 209 {
		t.Fatalf("bot: %+v", b)
	}
	m := v.Commanders[0].Mobs[0]
	if m.X != 6 || m.Y != 7 || m.Z == nil || *m.Z != 9.5 || m.HP != 50 || m.Victim != "7" {
		t.Fatalf("mob: %+v", m)
	}
	o := v.Commanders[0].Owned[0]
	if o.X != 4 || o.Y != 5 || o.Z != 6 || o.O != 1.5 || o.HP != 70 || o.Owner != 7 || o.Name != "Imp" || o.Kind != "p" {
		t.Fatalf("owned: %+v", o)
	}
	// An unknown guid or id in the same datagram is ignored, and a dead flag
	// turns the bot dead.
	next := posPayload(5, 7000)
	next.Bots = append(next.Bots, model.PosBot{G: 999, X: 100, Y: 100})
	next.Mobs = append(next.Mobs, model.PosMob{ID: "999", X: 100, Y: 100})
	next.Owned = append(next.Owned, model.PosOwned{ID: "999", X: 100, Y: 100})
	next.Bots[0].A = 0
	next.Bots[0].HP = 0
	if _, ok := s.ApplyCommanderPos(next); !ok {
		t.Fatal("second pos refused")
	}
	v = s.Commanders()
	if len(v.Commanders[0].Bots) != 1 || len(v.Commanders[0].Mobs) != 1 || len(v.Commanders[0].Owned) != 1 {
		t.Fatalf("unknown units were added: %+v", v.Commanders[0])
	}
	if b := v.Commanders[0].Bots[0]; b.Alive || b.HP != 0 || b.X != 9 {
		t.Fatalf("dead bot: %+v", b)
	}
}

func TestPosOlderThanReportIgnored(t *testing.T) {
	s := newTestStore(newClock())
	s.ApplyCommanders(posCommanders(5, 5000))
	if _, ok := s.ApplyCommanderPos(posPayload(5, 4999)); ok {
		t.Fatal("a position older than the last full report must be ignored")
	}
	if _, ok := s.ApplyCommanderPos(posPayload(5, 5000)); !ok {
		t.Fatal("a position of the report's own millisecond must be taken")
	}
}

func TestPosReorderIgnored(t *testing.T) {
	s := newTestStore(newClock())
	s.ApplyCommanders(posCommanders(5, 5000))
	if _, ok := s.ApplyCommanderPos(posPayload(5, 6000)); !ok {
		t.Fatal("first pos refused")
	}
	if _, ok := s.ApplyCommanderPos(posPayload(5, 6000)); ok {
		t.Fatal("a repeated pos must be ignored")
	}
	if _, ok := s.ApplyCommanderPos(posPayload(5, 5500)); ok {
		t.Fatal("an older pos must be ignored")
	}
	if _, ok := s.ApplyCommanderPos(posPayload(5, 7000)); !ok {
		t.Fatal("a newer pos refused")
	}
}

func TestPosUnknownCommanderIgnored(t *testing.T) {
	s := newTestStore(newClock())
	s.ApplyCommanders(posCommanders(5, 5000))
	p := posPayload(5, 6000)
	p.Commander = "Someone"
	if _, ok := s.ApplyCommanderPos(p); ok {
		t.Fatal("a binding that is not standing must be ignored")
	}
}

func TestPosOldSessionIgnored(t *testing.T) {
	s := newTestStore(newClock())
	s.ApplyCommanders(posCommanders(5, 5000))
	if _, ok := s.ApplyCommanderPos(posPayload(4, 9000000)); ok {
		t.Fatal("a pos of an older server session must be ignored")
	}
}

// TestPosDoesNotMutateHandedOutView: Commanders() shares the bots and mobs
// slices with the store, so a merge must copy them; a view handed out before
// the merge keeps its positions.
func TestPosDoesNotMutateHandedOutView(t *testing.T) {
	s := newTestStore(newClock())
	s.ApplyCommanders(posCommanders(5, 5000))
	before := s.Commanders()
	if _, ok := s.ApplyCommanderPos(posPayload(5, 6000)); !ok {
		t.Fatal("pos refused")
	}
	// Read through the view now: a struct copied before the merge would not
	// show an in-place change of the shared slice.
	b := before.Commanders[0].Bots[0]
	m := before.Commanders[0].Mobs[0]
	o := before.Commanders[0].Owned[0]
	if b.X != 1 || b.Y != 2 || b.HP != 10 || m.X != 5 || m.Y != 6 || m.Z == nil || *m.Z != 8.5 || m.HP != 90 || o.X != 1 || o.Y != 2 || o.HP != 80 {
		t.Fatalf("an earlier view changed: bot %+v mob %+v owned %+v", b, m, o)
	}
	after := s.Commanders()
	if a := after.Commanders[0].Bots[0]; a.X != 9 {
		t.Fatalf("fresh view: %+v", a)
	}
}

// TestPosMergesFacing: a position frame carries where a boss or elite looks (the module reads it with the boss overlay), the
// merge takes it for the mob it names, a frame without one leaves the report's facing, and a view read before the merge keeps
// the facing it was given.
func TestPosMergesFacing(t *testing.T) {
	s := newTestStore(newClock())
	report := posCommanders(5, 5000)
	facing := 0.5
	report.Commanders[0].Mobs[0].O = &facing
	if !s.ApplyCommanders(report) {
		t.Fatal("COMMANDERS refused")
	}
	before := s.Commanders()
	pos := posPayload(5, 6000)
	turned := 1.57
	pos.Mobs[0].O = &turned
	if _, ok := s.ApplyCommanderPos(pos); !ok {
		t.Fatal("pos refused")
	}
	after := s.Commanders()
	if m := after.Commanders[0].Mobs[0]; m.O == nil || *m.O != turned {
		t.Fatalf("the facing was not merged: %+v", m.O)
	}
	if m := before.Commanders[0].Mobs[0]; m.O == nil || *m.O != facing {
		t.Fatalf("the earlier view changed: %+v", m.O)
	}
	// A frame without the field keeps the standing facing and height (the fields are additive: an older module sends none).
	plain := posPayload(5, 7000)
	plain.Mobs[0].Z = nil
	if _, ok := s.ApplyCommanderPos(plain); !ok {
		t.Fatal("second pos refused")
	}
	if m := s.Commanders().Commanders[0].Mobs[0]; m.O == nil || *m.O != turned || m.Z == nil || *m.Z != 9.5 {
		t.Fatalf("a frame without o/z cleared them: %+v", m)
	}
	// A facing or height of 0 is a real value: it is merged like any other.
	pos = posPayload(5, 8000)
	zero := 0.0
	pos.Mobs[0].O = &zero
	pos.Mobs[0].Z = &zero
	if _, ok := s.ApplyCommanderPos(pos); !ok {
		t.Fatal("third pos refused")
	}
	if m := s.Commanders().Commanders[0].Mobs[0]; m.O == nil || *m.O != 0 || m.Z == nil || *m.Z != 0 {
		t.Fatalf("a facing/height of 0 was dropped: %+v", m)
	}
}

// The position report's percent keeps a mob's real current health in step with its reported maximum.
func TestPosUpdatesMobRealHealth(t *testing.T) {
	s := newTestStore(newClock())
	report := posCommanders(5, 5000)
	maxHP, curHP := uint32(120000), uint32(108000)
	report.Commanders[0].Mobs[0].MaxHP, report.Commanders[0].Mobs[0].CurHP = &maxHP, &curHP
	if !s.ApplyCommanders(report) {
		t.Fatal("COMMANDERS refused")
	}
	if _, ok := s.ApplyCommanderPos(posPayload(5, 6000)); !ok {
		t.Fatal("pos refused")
	}
	// posPayload reports 50% health.
	m := s.Commanders().Commanders[0].Mobs[0]
	if m.HP != 50 || m.MaxHP == nil || *m.MaxHP != 120000 || m.CurHP == nil || *m.CurHP != 60000 {
		t.Fatalf("mob real health not updated from percent: %+v", m)
	}
}
