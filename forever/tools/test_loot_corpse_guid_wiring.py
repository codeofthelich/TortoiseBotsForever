#!/usr/bin/env python3
"""Wiring pins for a loot row's corpse decision: one pure decision over the candidate corpses, re-made for every order.

A loot row names a unit by entry and point. Its corpse may lie at the point, or, for a trash unit that joined another group's
fight, wherever the unit died (Blackrock Depths' Flame Keepers and their torch). Which corpse the row walks to is ONE pure
decision (runtime/DungeonRunPolicy.h DecideLootTarget over LootCandidate: exists, lootable for the party, still
holds the item, reachable by the looter's own path, rejected before) returning Done / Target / Entry / Pause; the policy builds the
candidates from the facts (LootCandidatesOf) and decides again each time an order is built, so a despawn, an emptied corpse, an
item taken, or a failed walk falls through to the next candidate. The rule and every review finding are exercised in
tools/test_dungeon_run_policy.cpp, the read in forever/tools/test_run_facts.cpp; these checks pin the wiring:

  * the facts glue lists the entry's corpses at the plan's point and the row's own unit by its plan spawn, each with every
    member's loot view and the members whose own path does not reach it; the list is read while no order is out only, and
    never over a corpse the run remembers for the entry;
  * the policy decides before it sends a loot order (Done and Pause are handled; a Pause asks the next bot first), and the
    order names the Target by guid or is the plan's entry@point search carrying every non-target candidate as `skip:`;
  * a corpse answered gone or empty is rejected for the row, a walk or reach failure only for that bot, and the facts' own
    reading of a spent corpse (item taken, loot gone) rejects it after a refusal;
  * a bot with no loot view of the corpse answers on the loot rules, never as an emptied corpse.

Run: python3 -m unittest forever/tools/test_loot_corpse_guid_wiring.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
POLICY = (ROOT / "runtime" / "DungeonRunPolicy.h").read_text()
TASKS = (ROOT / "forever" / "src" / "host" / "run" / "TbRunTasks.cpp").read_text()
FACTS_PURE = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFactsPure.h").read_text()
FACTS_GLUE = (ROOT / "forever" / "src" / "host" / "run" / "TbRunFacts.cpp").read_text()


def function_body(source, signature_regex):
    m = re.search(signature_regex, source)
    assert m, f"function not found: {signature_regex}"
    start = source.index("{", m.end())
    depth = 0
    for i in range(start, len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[start:i + 1]
    raise AssertionError("unbalanced braces")


class LootCorpseGuidWiring(unittest.TestCase):
    def test_radius_constant_is_the_sane_party_distance(self):
        m = re.search(r"constexpr float kLootCorpsePartyYd = ([0-9.]+)f;", POLICY)
        self.assertIsNotNone(m, "kLootCorpsePartyYd is not declared")
        self.assertGreater(float(m.group(1)), 0.0)
        self.assertLessEqual(float(m.group(1)), 150.0, "the loot carrier must stay inside AiPlayerbot.ReactDistance (150)")

    def test_the_decision_is_pure_and_returns_the_five_outcomes(self):
        body = function_body(POLICY, r"inline LootTargetDecision DecideLootTarget\(const std::vector<LootCandidate>& cands, bool itemRow,\s*bool itemInParty\)")
        for kind in ("Done", "Target", "Pause", "Entry"):
            self.assertIn("LootTargetKind::" + kind, body)
        # the item in the party first; the plan's point before the displaced unit; a target before pausing
        self.assertLess(body.index("itemRow && itemInParty"), body.index("LootTargetKind::Target"))
        self.assertLess(body.index("LootTargetKind::Target"), body.index("LootTargetKind::Pause"))
        self.assertIn("cands[i].planPoint == (pass == 0)", body)
        for fact in ("c.exists", "c.rejected", "c.lootable", "c.hasItem", "cands[i].reachable"):
            self.assertIn(fact, body)
        self.assertIn("d.skip.push_back(c.guid)", body, "the entry search must leave every corpse that is no target out")
        enum = re.search(r"enum class LootTargetKind\s*\{(.*?)\};", POLICY, re.S)
        self.assertIsNotNone(enum)
        self.assertNotIn("Run", body.split("{", 1)[0], "the decision takes the candidates, never the run or the facts")

    def test_candidates_apply_the_row_memory_and_the_reach_rules(self):
        body = function_body(POLICY, r"inline std::vector<LootCandidate> LootCandidatesOf\(const Run& r, const Facts& f, const std::string& bot\)")
        self.assertIn("ai::PlanDistance(c.x, c.y, c.z, f.leadX, f.leadY, f.leadZ) > kLootCorpsePartyYd", body)
        self.assertIn("f.moveReachYd > 0.0f", body)
        self.assertIn("m.name == bot", body)
        self.assertIn("<= f.moveReachYd", body)
        self.assertIn("c.unreachableFor.begin(), c.unreachableFor.end(), bot", body, "this bot's own path read, not the lead's")
        self.assertIn("!LootBotRejected(r, bot, c.guid)", body, "and this bot's failed walks")
        self.assertNotIn("despawn", body, "no estimate removes a corpse")
        self.assertIn("r.lootRejected", body, "a corpse answered gone or empty is rejected for the row")
        # only the displaced unit's corpse is held to the party and reach limits; the plan's point is what the row always searched
        self.assertLess(body.index("if (!c.planPoint)"), body.index("kLootCorpsePartyYd"))

    def test_the_order_prefers_the_remembered_corpse_then_the_decision(self):
        body = function_body(POLICY, r"inline std::string LootOrderText\(Run& r, const PlanStep& s, const std::string& bot, const Facts& f\)")
        self.assertIn("r.corpses.find(s.entry)", body)
        self.assertIn("DecideLootRow(r, f, s, bot, cands)", body)
        self.assertIn("d.kind == LootTargetKind::Target", body)
        self.assertIn("r.lootOrderCorpseGuid = guid", body)
        self.assertIn("EntryArg(s.entry, s.x, s.y, s.z)", body, "the row's entry@point search must stay the fallback")
        self.assertIn('" skip:"', body, "the entry search carries every non-target candidate as skip")
        self.assertLess(body.index("r.corpses.find(s.entry)"), body.index("DecideLootRow(r, f, s, bot, cands)"))

    def test_the_decision_is_made_before_an_order_goes_out(self):
        task = function_body(POLICY, r"inline void TaskStep\(Run& r, const Facts& f, const PlanStep& s, std::string& order\)")
        decide = task.index("DecideLootRow(r, f, s, looter, cands)")
        sent = task.index("r.orderSent = true;")
        self.assertLess(decide, sent)
        self.assertIn("!r.corpses.count(s.entry)", task[:decide][-450:], "a remembered corpse is never decided")
        between = task[decide:sent]
        for kind in ("Done", "Pause"):
            self.assertIn("LootTargetKind::" + kind, between)
        self.assertNotIn("LootTargetKind::Wait", POLICY)
        self.assertIn("NextLootBot(r, f, s)", between, "a pause asks the next bot first (a path failure is per bot)")
        self.assertIn("LootTargetKind::Done", between)

    def test_the_loot_rules_roster_is_per_corpse_and_bot(self):
        self.assertRegex(POLICY, r"constexpr std::size_t kLootRightsTriesPerCorpse = [1-9]")
        cands = function_body(POLICY, r"inline std::vector<LootCandidate> LootCandidatesOf\(const Run& r, const Facts& f, const std::string& bot\)")
        self.assertIn("r.lootAsked", cands, "the pairs asked decide rejected and deferred")
        self.assertIn("p.first == bot", cands, "a refusal is held against that bot's corpse only")
        self.assertIn("kLootRightsTriesPerCorpse", cands)
        nxt = function_body(POLICY, r"inline std::string NextLootCandidateBot\(const Run& r, const Facts& f, const PlanStep& s, std::uint64_t current\)")
        self.assertIn("DecideLootRow(r, f, s, bot, cands)", nxt, "each bot is asked about the corpse the decision names for it")
        task = function_body(POLICY, r"inline void TaskStep\(Run& r, const Facts& f, const PlanStep& s, std::string& order\)")
        self.assertIn("r.lootAsked.emplace_back(", task)
        self.assertLess(task.index("NextLootCandidateBot(r, f, s, r.lootOrderCorpseGuid)"), task.index("LootGivenUp(r, f, s);"))
        self.assertNotIn("lootDeferred", POLICY)
        self.assertNotIn("lootExhausted", POLICY)

    def test_a_walk_timeout_and_the_stand_point_probe(self):
        self.assertIn('"did not reach the object in time"', POLICY[POLICY.index("kLootWalkFailedTexts[]"):][:400])
        body = FACTS_GLUE[FACTS_GLUE.index("bool LootCorpses("):]
        body = body[:body.index("out.push_back(c);")]
        self.assertIn("tasks::kCorpseRangeYd", body, "a member in the task's own range needs no path")
        self.assertIn("RemoteCommander::StandingPoint(", body, "the path goes toward the stand point the task walks to")
        self.assertIn("fx::LootMemberReaches(withinRange, path, sx, sy, sz)", body)

    def test_a_chest_of_the_rows_entry_keeps_the_entry_order(self):
        self.assertIn("!w.LootObjectAtPoint(*step) && w.LootCorpses(*step, cands)", FACTS_PURE)
        body = FACTS_GLUE[FACTS_GLUE.index("bool LootObjectAtPoint("):][:400]
        self.assertIn("ReadObject(step.entry, step.x, step.y, step.z, tasks::kEntrySearchYd).found", body)

    def test_a_corpse_beyond_one_bots_reach_stays_a_candidate(self):
        body = function_body(POLICY, r"inline std::vector<LootCandidate> LootCandidatesOf\(const Run& r, const Facts& f, const std::string& bot\)")
        self.assertIn("k.reachable = inReach &&", body, "the reach is a per-bot reachability, not a drop from the list")

    def test_a_spent_corpse_is_rejected_after_a_refusal(self):
        spent = function_body(POLICY, r"inline bool LootCandidateSpent\(const Facts& f, std::uint64_t guid\)")
        self.assertIn("!c.lootable || !c.hasItem", spent)
        task = function_body(POLICY, r"inline void TaskStep\(Run& r, const Facts& f, const PlanStep& s, std::string& order\)")
        self.assertIn("r.lootOrderCorpseGuid && LootCandidateSpent(f, r.lootOrderCorpseGuid)", task)
        self.assertLess(task.index("LootCandidateSpent(f, r.lootOrderCorpseGuid)"), task.index("next = NextLootBot(r, f, s);"),
            "the corpse's own state is read before the next bot is asked")

    def test_the_item_absent_answer_is_a_rights_refusal_for_a_listed_corpse(self):
        self.assertIn('kLootItemAbsentText = "That item was not in the loot for this bot"', POLICY)
        self.assertIn("That item was not in the loot for this bot", (ROOT / "forever" / "src" / "host" / "run" / "TbRunTasksPure.h").read_text(),
            "the policy's text must be the host's")
        refused = function_body(POLICY, r"inline void LootRefused\(Run& r, const PlanStep& s, const std::string& text\)")
        self.assertIn("r.lootOrderCorpseGuid && text.find(kLootItemAbsentText)", refused)
        task = function_body(POLICY, r"inline void TaskStep\(Run& r, const Facts& f, const PlanStep& s, std::string& order\)")
        self.assertIn("r.lootOrderCorpseGuid && f.taskText.find(kLootItemAbsentText)", task)

    def test_gone_and_bot_only_answers_are_told_apart(self):
        gone = function_body(POLICY, r"inline bool LootCorpseGoneText\(const std::string& text\)")
        for text in ("kLootGuidGoneText", "kLootHandleGoneText", "kLootActNoCorpseText", "kLootWalkGoneText"):
            self.assertIn(text, gone)
        self.assertNotIn("kLootTooFarText", gone, "a bot out of reach says nothing about the corpse")
        self.assertNotIn("kLootEmptyText", gone, "one bot's personal view all taken says nothing about the other members' views")
        self.assertNotIn("kLootRightsText", gone, "another member's turn says nothing about the corpse's contents")
        bot = function_body(POLICY, r"inline bool LootBotCannotReachText\(const std::string& text\)")
        self.assertIn("kLootTooFarText", bot)
        self.assertIn("kLootEmptyText", bot, "an empty personal view is held against that bot only")
        self.assertIn("kLootWalkFailedTexts", bot)
        rejected = function_body(POLICY, r"inline void LootCorpseRejected\(Run& r, const PlanStep& s, const std::string& answer, bool botOnly\)")
        self.assertIn("r.lootBotRejected.emplace_back", rejected)
        self.assertIn("r.lootRejected.push_back(guid)", rejected)
        self.assertIn("LootForgetAnswers(r)", rejected)
        forget = function_body(POLICY, r"inline void LootForgetAnswers\(Run& r\)")
        self.assertIn("r.lootOrderCorpseGuid = 0", forget)
        self.assertIn("r.orderSent = false", forget)
        self.assertIn("EnterPhase(r, Phase::Begin)", forget)
        self.assertIn("r.lootTried.clear()", rejected, "another corpse is another walk: every bot is asked for it")
        task = function_body(POLICY, r"inline void TaskStep\(Run& r, const Facts& f, const PlanStep& s, std::string& order\)")
        self.assertIn("r.lootOrderCorpseGuid && LootCorpseUnusableText(f.taskText)", task, "the task's own answer is read")
        self.assertIn("LootCorpseRejected(r, s, f.taskText, !LootCorpseGoneText(f.taskText))", task)
        self.assertLess(task.index("LootCorpseUnusableText(f.taskText)"), task.index("GoneIsDone(&s, f.taskText)"),
            "the plan point is searched before gone-is-done counts the row")
        refused_fn = function_body(POLICY, r"TB_RUN_FN void OrderRefused\(")
        self.assertIn("r.lootOrderCorpseGuid && LootCorpseUnusableText(answer)", refused_fn, "a refused guid is read too")
        self.assertIn("LootCorpseRejected(r, *s, answer, !LootCorpseGoneText(answer))", refused_fn)

    def test_a_missing_loot_view_is_not_an_empty_corpse(self):
        body = function_body(TASKS, r"ActResult BeginLootAct\(")
        no_view = body.index("if (!loot)")
        exhausted = body.index("if (loot->isLooted())")
        self.assertLess(no_view, exhausted, "the missing view is its own answer")
        self.assertIn("LootRightsText()", body[no_view:exhausted],
            "a bot without a loot view answers on the loot rules: the next bot may still take the corpse")
        self.assertNotIn("LootEmptyText()", body[no_view:exhausted],
            "the empty text is the party's proof that the corpse's loot is taken")
        tail = body[exhausted:]
        self.assertLess(tail.index("LootEmptyText()"), tail.index("This corpse has "),
            "only an exhausted corpse says empty; every other case keeps the loot rules' answer")

    def test_both_loot_orders_pass_the_facts(self):
        task = function_body(POLICY, r"inline void TaskStep\(Run& r, const Facts& f, const PlanStep& s, std::string& order\)")
        self.assertIn("LootOrderText(r, s, bot, f)", task)
        ffa = function_body(POLICY, r"inline bool LootFfaStep\(Run& r, const Facts& f, const PlanStep& s, std::string& order\)")
        self.assertIn("LootOrderText(r, s, f.carrier, f)", ffa)

    def test_the_read_runs_on_a_loot_row_with_no_order_out_and_never_over_a_remembered_corpse(self):
        body = function_body(FACTS_PURE, r"inline void ReadStepFacts\(")
        self.assertIn("if (step->kind == ai::PlanStepKind::Loot && ownStep && !run.orderSent && !run.corpses.count(step->entry))", body)
        self.assertIn("w.LootCorpses(*step, cands)", body)
        self.assertNotIn("PathFromLead", body[body.index("w.LootCorpses"):body.index("f.lootCands = cands;")], "reachability is each member's own path, read by the glue, never the lead's alone")
        self.assertIn("f.lootCandsRead = true;", body)
        self.assertIn("f.lootCands = cands;", body)

    def test_a_path_that_ends_short_is_no_way(self):
        body = function_body(FACTS_PURE, r"inline bool LootPathReaches\(PathObs const& p, float x, float y, float z\)")
        self.assertIn("!p.valid", body)
        self.assertIn("p.noPath", body)
        self.assertIn("p.incomplete", body)
        self.assertIn("kLootPathEndYd", body)

    def test_a_world_that_cannot_answer_reads_nothing(self):
        m = re.search(r"virtual bool LootCorpses\(ai::PlanStep const& /\*step\*/, DungeonRun::LootCandFact.*&/\*out\*/\) \{ return false; \}", FACTS_PURE) or \
            re.search(r"virtual bool LootCorpses\(ai::PlanStep const& /\*step\*/, std::vector<DungeonRun::LootCandFact>& /\*out\*/\) \{ return false; \}", FACTS_PURE)
        self.assertIsNotNone(m, "LootCorpses must default to 'not read' (no build of the facts half can guess a corpse)")

    def test_the_glue_lists_the_corpses_at_the_point_and_the_rows_own_unit(self):
        body = function_body(FACTS_GLUE, r"bool LootCorpses\(ai::PlanStep const& step, std::vector<DungeonRun::LootCandFact>& out\) override")
        self.assertIn("_c.map->GetId() != plan->map", body)
        self.assertIn("GetCreatureListWithEntryInGrid(bodies, step.entry, range)", body)
        self.assertIn("tasks::kEntrySearchYd", body, "the same match the by-entry loot search makes")
        self.assertIn("body->IsAlive()", body, "only a dead body is a corpse")
        self.assertIn("LootSpawnOfStep(_c, step)", body, "the row's own unit by its plan spawn")
        self.assertIn("GetCreatureBySpawnId(spawnId)", body)
        self.assertIn("for (Player* member : members)", body, "every party member's loot view, not one bot's")
        self.assertIn("body->GetLootForPlayer(member)", body)
        self.assertIn("loot->isLooted()", body)
        self.assertIn("item.itemid == step.item && !item.is_looted", body)
        self.assertIn("listed", body, "a corpse at the point that is also the unit's is listed once")
        self.assertIn("QueryPath(_c, member, sx, sy, sz)", body, "each member's own path, toward its stand point")
        self.assertIn("c.unreachableFor.push_back", body)
        self.assertNotIn("GetRespawnTime", body, "no despawn estimate excludes a corpse")

    def test_the_host_resolves_own_fight_units_on_the_first_quiet_tick(self):
        read_facts = function_body(FACTS_GLUE, r"bool ReadFacts\(RunRec& rec, uint32 nowMs, DungeonRun::Facts& f, FactsReport\* report\)")
        self.assertIn("ReadOwnFightUnits(c, f.ownFightUnits)", read_facts)
        self.assertIn("c.rec->run.fighting", read_facts)

    def test_the_glue_finds_the_spawn_nearest_the_rows_point(self):
        body = function_body(FACTS_GLUE, r"uint32 LootSpawnOfStep\(Ctx& c, ai::PlanStep const& step\)")
        self.assertIn("SpawnsOfEntryOnMap(c.map, step.entry)", body)
        self.assertIn("tasks::kEntrySearchYd", body)
        self.assertIn("ai::PlanDistance(spawn.x, spawn.y, spawn.z, step.x, step.y, step.z)", body)
        self.assertIn("spawn.spawnId < best", body, "equal distances keep the lowest spawn id (deterministic)")


if __name__ == "__main__":
    unittest.main()
