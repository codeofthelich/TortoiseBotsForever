"""Wiring checks for #809 (run observability): the glue that no standalone test can run.

The pure rules (death text, the cause table, the wipe rule, the left text and the one-event-per-absence mark) are proved by
forever/tools/test_run_observe.cpp. This file pins that the host calls them: the killing blow is recorded from the unit script's death
hook (TbHostBehaviourFeed.cpp), the run tick takes the cause once per death (TbRun.cpp NoteDeath), a member out of the world is written
as left and is not a death, the logout writes its own left event while the party still has the member, and the wipe uses the party rule.

Run: python3 -m unittest forever/tools/test_run_observe_wiring.py  (from the repo root)
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


def body_of(text, signature):
    """The text of the function whose signature line starts with `signature` (brace-matched)."""
    start = text.find(signature)
    if start < 0:
        return ""
    brace = text.find("{", start)
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:i + 1]
    return ""


class RunObserveWiring(unittest.TestCase):
    def test_feed_records_the_killer_from_the_death_hook(self):
        feed = read("forever/src/host/TbHostBehaviourFeed.cpp")
        self.assertEqual(feed.count("TortoiseBots::run::deathcause::Record(GuidKeyCompat(victim->GetGUID()), std::move(cause));"), 1)
        self.assertEqual(feed.count("cause.killerGuid = GuidTextCompat(killer->GetGUID());"), 1)
        self.assertIn("ai->GetLastKiller()", feed)

    def test_unit_script_still_calls_the_feed_before_the_death_is_handled(self):
        scripts = read("forever/src/TbScripts.cpp")
        self.assertEqual(scripts.count("tbhost::botai::NoteKiller(victim, killer);"), 1)
        self.assertLess(scripts.index("tbhost::botai::NoteKiller(victim, killer);"),
                        scripts.index("TortoiseBots::cmd::NoteDeath(player);"))

    def test_tick_takes_the_cause_once_per_death(self):
        run = read("forever/src/host/run/TbRun.cpp")
        self.assertEqual(run.count("run::deathcause::Take(GuidKeyCompat(fallen->GetGUID()), nowMs, cause);"), 1)
        self.assertEqual(run.count("NoteDeath(rec, nowMs, current, name);"), 1)
        self.assertIn('NoteWithUnit(rec, nowMs, "death", step, unit,', run)

    def test_the_cause_table_is_guarded_for_map_threads(self):
        wrapper = read("forever/src/host/run/TbRunDeathCause.cpp")
        self.assertEqual(wrapper.count("std::mutex& TableMutex()"), 1)
        # Both entries (the hook's record and the tick's take) hold the one lock.
        self.assertEqual(wrapper.count("std::lock_guard<std::mutex> lock(TableMutex());"), 2)
        self.assertIn("RecordDeathCause(victim, std::move(cause));", wrapper)
        self.assertIn("return TakeDeathCause(victim, nowMs, out);", wrapper)
        # No production file reaches the unlocked primitives around the wrapper (the pure header defines them, the wrapper is the
        # only caller; the pure test is single-threaded and reads its table directly).
        unlocked = ("RecordDeathCause(", "TakeDeathCause(", "DeathCauseTable(", "DeathCauseSeq(")
        skip = {
            ROOT / "forever/src/host/run/TbRunObservePure.h",
            ROOT / "forever/src/host/run/TbRunDeathCause.cpp",
        }
        src = ROOT / "forever/src"
        for path in sorted(src.rglob("*")):
            if path.suffix not in (".cpp", ".h") or path in skip:
                continue
            text = path.read_text(encoding="utf-8")
            for token in unlocked:
                self.assertNotIn(token, text, f"{path} reaches the unlocked cause table")
        # The pure test stays the single-threaded one it was (the lock is proved above, not there).
        pure = read("forever/tools/test_run_observe.cpp")
        self.assertNotIn("mutex", pure)

    def test_absent_members_are_left_not_dead(self):
        run = read("forever/src/host/run/TbRun.cpp")
        self.assertIn('Note(rec, nowMs, "left", current, run::LeftWorldText(name));', run)
        self.assertIn("if (!absent.count(name))\n            dead.insert(name);", run)
        self.assertIn("std::set<std::string> seenAbsent;", read("forever/src/host/run/TbRun.h"))

    def test_only_a_member_really_out_of_the_world_is_left(self):
        run = read("forever/src/host/run/TbRun.cpp")
        # A connected member (a zone-in, a teleport) is not left: only the absent ones the core no longer has connected.
        self.assertIn("ObjectAccessor::FindConnectedPlayerByName(name)", run)
        self.assertIn("std::set<std::string> gone = run::GoneFromWorld(absent, connected);", run)
        self.assertIn("for (std::string const& name : gone)\n        if (LeftOnce(rec.seenAbsent, name))", run)
        self.assertIn("rec.seenAbsent = std::move(gone);", run)

    def test_logout_writes_left_before_the_party_loses_the_member(self):
        mgr = read("forever/src/TbBotMgr.cpp")
        body = body_of(mgr, "void BotMgr::OnPlayerLogout(Player* player)")
        self.assertEqual(body.count("run::NoteMemberLeft(player);"), 1)
        self.assertLess(body.index("run::NoteMemberLeft(player);"),
                        body.index("player->RemoveFromGroup(GROUP_REMOVEMETHOD_LEAVE);"),
                        "the left event must be written while the run still has the member in its party")

    def test_the_logout_hook_writes_left_only_for_a_live_run(self):
        run = read("forever/src/host/run/TbRun.cpp")
        body = body_of(run, "void NoteMemberLeft(Player* member)")
        self.assertIn("RunOfGroupLeader(group->GetLeaderGUID())", body)
        self.assertIn("if (!rec || Ended(*rec))", body)
        self.assertIn("if (!LeftOnce(rec->seenAbsent, name))", body)
        self.assertIn('Note(*rec, nowMs, "left", current, LeftWorldText(name));', body)

    def test_a_death_before_the_logout_is_counted_not_lost(self):
        run = read("forever/src/host/run/TbRun.cpp")
        body = body_of(run, "void NoteMemberLeft(Player* member)")
        # The tick never reads this member again; its death is counted from the cause the kill hook recorded.
        self.assertIn("if (!member->IsAlive() && !rec->seenDead.count(name))", body)
        self.assertIn("rec->seenDead.insert(name);", body)
        self.assertIn("++rec->deaths;", body)
        self.assertIn("NoteDeath(*rec, nowMs, current, name);", body)

    def test_no_other_path_writes_a_left_event_for_a_world_leave(self):
        # The tick reads a really absent member and the logout hook writes its own leave; a zone-in or a teleport goes through neither
        # (the core keeps it connected) and no map-change hook calls the logout writer.
        callers = set()
        for path in sorted((ROOT / "forever/src").rglob("*")):
            if path.suffix not in (".cpp", ".h"):
                continue
            if "NoteMemberLeft(" in path.read_text(encoding="utf-8"):
                callers.add(path.relative_to(ROOT).as_posix())
        self.assertEqual(callers, {
            "forever/src/TbBotMgr.cpp",
            "forever/src/host/run/TbRun.cpp",
            "forever/src/host/run/TbRunHooks.h",
        })

    def test_a_dead_member_keeps_its_mark_across_an_absence(self):
        run = read("forever/src/host/run/TbRun.cpp")
        self.assertIn("rec.seenDead = run::SeenDeadNext(rec.seenDead, dead, absent);", run)
        # The mark is not overwritten by the in-world dead alone, which dropped an absent member's mark and counted its return as a death.
        self.assertNotIn("rec.seenDead = std::move(dead);", run)

    def test_wipe_uses_the_party_rule(self):
        run = read("forever/src/host/run/TbRun.cpp")
        self.assertIn("bool const wipe = run::PartyWiped(uint32(f->total), uint32(f->absentNames.size()), uint32(f->alive));", run)
        self.assertNotIn("bool const wipe = f->total > 0 && f->alive == 0;", run)

    def test_events_ring_holds_at_least_200_rows(self):
        header = read("forever/src/host/run/TbRun.h")
        self.assertIn("constexpr size_t kEventRing = 1024;", header)


if __name__ == "__main__":
    unittest.main()
