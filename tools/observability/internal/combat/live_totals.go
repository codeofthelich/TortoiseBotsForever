// The live fight's running totals: what each unit did and took over the whole fight, summed from the hit rows as they
// arrive (the event log is capped at LiveLogMax, so a long fight cannot be summed from it afterwards).

package combat

import (
	"encoding/json"
	"sort"
	"strconv"
)

// LiveTotalsSpells bounds the spells kept per unit and kind in an answer (the biggest by amount).
const LiveTotalsSpells = 8

// liveTotalsUnitsMax bounds the units one fight tracks: a fight's hit rows name the group, its commander and the
// creatures they fight, so this only stops a runaway datagram stream from growing the map without end.
const liveTotalsUnitsMax = 400

// LiveSpellTotal is one spell's sum in a unit's damage or healing.
type LiveSpellTotal struct {
	Spell  string `json:"spell"`
	School uint32 `json:"school,omitempty"`
	Amount uint64 `json:"amount"`
	Hits   uint32 `json:"hits"`
	Crits  uint32 `json:"crits,omitempty"`
}

// LiveUnitTotal is one unit's totals over the live fight. ID is the id the hit rows name it by: a player's guid, or the
// low 32 bits of a creature's key.
type LiveUnitTotal struct {
	ID         string           `json:"id"`
	Damage     uint64           `json:"damage"`
	Healing    uint64           `json:"healing"`
	Taken      uint64           `json:"taken"`
	Deaths     int              `json:"deaths,omitempty"`
	DmgSpells  []LiveSpellTotal `json:"dmg_spells,omitempty"`
	HealSpells []LiveSpellTotal `json:"heal_spells,omitempty"`
}

// LiveTotals is the answer of Store.LiveTotals: the fight's key and its units' totals.
type LiveTotals struct {
	Key     string          `json:"key"`
	Ended   bool            `json:"ended,omitempty"` // the fight is over: these are the last fight's totals
	Name    string          `json:"name,omitempty"`  // the boss, else the plan leg, of the fight
	StartMs int64           `json:"start_ms"`
	FightMs uint32          `json:"fight_ms"`
	Units   []LiveUnitTotal `json:"units"`
}

type liveHit struct {
	G  uint64 `json:"g"`
	TG string `json:"tg"`
	A  uint64 `json:"a"`
	H  int    `json:"h"`
	C  int    `json:"c"`
	S  string `json:"s"`
	SC uint32 `json:"sc"`
	HN uint32 `json:"hn"`
}

type unitTotals struct {
	damage, healing, taken uint64
	deaths                 int
	dmg, heal              map[string]*LiveSpellTotal
}

func (lf *liveFight) totalsFor(id string) *unitTotals {
	if lf.totals == nil {
		lf.totals = make(map[string]*unitTotals)
	}
	u := lf.totals[id]
	if u == nil {
		if len(lf.totals) >= liveTotalsUnitsMax {
			return nil
		}
		u = &unitTotals{}
		lf.totals[id] = u
	}
	return u
}

// addTotals counts one event of the fight: a hit row into its source's damage or healing and its target's damage
// taken, a death into the dead member's count.
func (lf *liveFight) addTotals(raw json.RawMessage, kind string) {
	switch kind {
	case "hit":
		var h liveHit
		if json.Unmarshal(raw, &h) != nil || h.A == 0 || h.G == 0 {
			return
		}
		hits := h.HN
		if hits == 0 {
			hits = 1
		}
		src := lf.totalsFor(strconv.FormatUint(h.G, 10))
		if src != nil {
			book := &src.dmg
			if h.H != 0 {
				src.healing += h.A
				book = &src.heal
			} else {
				src.damage += h.A
			}
			if *book == nil {
				*book = make(map[string]*LiveSpellTotal)
			}
			name := h.S
			if name == "" {
				name = "Melee"
			}
			sp := (*book)[name]
			if sp == nil {
				sp = &LiveSpellTotal{Spell: name, School: h.SC}
				(*book)[name] = sp
			}
			sp.Amount += h.A
			sp.Hits += hits
			if h.C != 0 {
				sp.Crits++
			}
		}
		if h.H == 0 && h.TG != "" {
			if dst := lf.totalsFor(h.TG); dst != nil {
				dst.taken += h.A
			}
		}
	case "death":
		var d struct {
			G uint64 `json:"g"`
		}
		if json.Unmarshal(raw, &d) == nil && d.G != 0 {
			if u := lf.totalsFor(strconv.FormatUint(d.G, 10)); u != nil {
				u.deaths++
			}
		}
	}
}

func topSpells(book map[string]*LiveSpellTotal) []LiveSpellTotal {
	out := make([]LiveSpellTotal, 0, len(book))
	for _, sp := range book {
		out = append(out, *sp)
	}
	sort.Slice(out, func(i, j int) bool {
		if out[i].Amount != out[j].Amount {
			return out[i].Amount > out[j].Amount
		}
		return out[i].Spell < out[j].Spell
	})
	if len(out) > LiveTotalsSpells {
		out = out[:LiveTotalsSpells]
	}
	return out
}

// totalsLocked snapshots a live row's sums.
func (s *Store) totalsLocked(commander string, row *liveFight) LiveTotals {
	sum := s.liveSummaryLocked(commander, row)
	out := LiveTotals{Key: sum.Key, StartMs: row.header.StartMs, FightMs: row.header.FightMs, Units: []LiveUnitTotal{},
		Name: row.header.BossName}
	if out.Name == "" {
		out.Name = row.header.Leg
	}
	if row.ended && row.endDur > 0 {
		out.FightMs = row.endDur
	}
	for id, u := range row.totals {
		out.Units = append(out.Units, LiveUnitTotal{ID: id, Damage: u.damage, Healing: u.healing, Taken: u.taken,
			Deaths: u.deaths, DmgSpells: topSpells(u.dmg), HealSpells: topSpells(u.heal)})
	}
	sort.Slice(out.Units, func(i, j int) bool { return out.Units[i].ID < out.Units[j].ID })
	return out
}

// keepLastTotalsLocked remembers a leaving live row's sums as the commander's last fight (a row with no hit rows, as
// from a module without them, leaves the previous one in place).
func (s *Store) keepLastTotalsLocked(commander string, row *liveFight) {
	if row == nil || len(row.totals) == 0 {
		return
	}
	t := s.totalsLocked(commander, row)
	t.Ended = true
	s.last[commander] = t
}

// dropLiveLocked removes the commander's live row, keeping its totals as the last fight's.
func (s *Store) dropLiveLocked(commander string) {
	s.keepLastTotalsLocked(commander, s.live[commander])
	delete(s.live, commander)
}

// LiveTotals returns the running totals of the commander's live fight, else those of the fight that last ended
// (Ended set); false when there is neither.
func (s *Store) LiveTotals(commander string) (LiveTotals, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if row := s.live[commander]; row != nil {
		return s.totalsLocked(commander, row), true
	}
	t, ok := s.last[commander]
	return t, ok
}
