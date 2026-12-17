package combat

import "testing"

// TestLiveTotals: hit rows sum into the source's damage or healing (per spell, with hits and crits) and the target's
// damage taken; deaths count per member; the sums outlive the capped event log.
func TestLiveTotals(t *testing.T) {
	s := newLiveStore(t)
	s.ApplyEvents(liveEvents(liveHeader(),
		`{"k":"hit","t":100,"g":11,"tg":"66","a":300,"h":0,"c":1,"s":"Sinister Strike","sc":1,"hn":2}`,
		`{"k":"hit","t":200,"g":11,"tg":"66","a":100,"h":0,"c":0,"s":"Sinister Strike","sc":1,"hn":1}`,
		`{"k":"hit","t":250,"g":11,"tg":"66","a":50,"h":0,"c":0,"s":"","sc":1,"hn":1}`,
		`{"k":"hit","t":300,"g":66,"tg":"12","a":80,"h":0,"c":0,"s":"Melee","sc":1,"hn":1}`,
		`{"k":"hit","t":400,"g":13,"tg":"12","a":200,"h":1,"c":0,"s":"Renew","sc":2,"hn":3}`,
		deathEvent(500, "Tank"),
	), liveNow)
	for i := 0; i < LiveLogMax+10; i++ { // past the log ring: the sums keep counting
		dg := liveEvents(liveHeader(), `{"k":"hit","t":600,"g":11,"tg":"66","a":1,"h":0,"c":0,"s":"Sinister Strike","sc":1,"hn":1}`)
		dg.Seq = uint64(5000 + i)
		s.ApplyEvents(dg, liveNow)
	}
	tot, ok := s.LiveTotals("Gbmage")
	if !ok {
		t.Fatal("no totals")
	}
	by := map[string]LiveUnitTotal{}
	for _, u := range tot.Units {
		by[u.ID] = u
	}
	rogue := by["11"]
	want := uint64(450 + LiveLogMax + 10)
	if rogue.Damage != want || len(rogue.DmgSpells) != 2 || rogue.DmgSpells[0].Spell != "Sinister Strike" ||
		rogue.DmgSpells[0].Hits != uint32(3+LiveLogMax+10) || rogue.DmgSpells[0].Crits != 1 || rogue.DmgSpells[1].Spell != "Melee" {
		t.Fatalf("rogue = %+v (want damage %d)", rogue, want)
	}
	if by["12"].Taken != 80 || by["13"].Healing != 200 || by["13"].HealSpells[0].Hits != 3 || by["700"].Deaths != 1 {
		t.Fatalf("tank %+v priest %+v dead %+v", by["12"], by["13"], by["700"])
	}
	if by["66"].Taken != want || by["66"].Damage != 80 {
		t.Fatalf("creature = %+v", by["66"])
	}
	if _, ok := s.LiveTotals("Nobody"); ok {
		t.Fatal("no live row must report false")
	}
}

// TestLiveTotalsLastFight: when the live row goes (a short fight's end here) its sums stay as the last fight's.
func TestLiveTotalsLastFight(t *testing.T) {
	s := newLiveStore(t)
	s.ApplyEvents(liveEvents(liveHeader(), `{"k":"hit","t":100,"g":11,"tg":"66","a":300,"h":0,"c":0,"s":"Backstab","sc":1,"hn":1}`), liveNow)
	s.ApplyEvents(nextEvents(nil, `{"k":"end","t":3000,"o":"wipe","dur":3000,"kept":false}`), liveNow)
	if _, live := s.LiveSince("Gbmage", 0, ""); live {
		t.Fatal("the short fight's live row must be gone")
	}
	tot, ok := s.LiveTotals("Gbmage")
	if !ok || !tot.Ended || tot.Name != "Magmadar" || tot.FightMs != 3000 || len(tot.Units) != 2 || tot.Units[0].Damage != 300 || tot.Units[1].Taken != 300 {
		t.Fatalf("last = %+v ok=%v", tot, ok)
	}
}
