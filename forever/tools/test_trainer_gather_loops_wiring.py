"""Wiring tests for the trainer refusal memory and the gather search backoff.

The player-facing bug report (party 2026-12-14): a hunter kept asking a pet trainer for ranks its pet already knew,
trainer visits replayed the same refused rows, and the gather probe relaunched its background node search every time
the bot walked off the search origin.

Run:
  python3 -m unittest forever/tools/test_trainer_gather_loops_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOWN = (ROOT / "forever/src/host/TbHostTown.cpp").read_text()
TOWN_H = (ROOT / "forever/src/host/TbHostTown.h").read_text()
TRAVEL = (ROOT / "forever/src/host/TbHostTravelPurposes.cpp").read_text()
PLAN = (ROOT / "forever/src/host/travel/TbGatherTripPlan.h").read_text()
RPG_TRIGGERS = (ROOT / "ai/playerbot/strategy/triggers/RpgTriggers.cpp").read_text()
TRAINER_ACTION = (ROOT / "ai/playerbot/strategy/actions/TrainerAction.cpp").read_text()
DOWNTIME = (ROOT / "forever/src/host/TbHostDowntime.cpp").read_text()


def function(text, signature):
    fn = text[text.index(signature):]
    return fn[:fn.index("\n}\n")]


class TrainerGatherLoopsWiring(unittest.TestCase):
    def test_trainer_row_knowledge_checks_taught_and_pet_higher_rank(self):
        self.assertIn("bool TrainerRowAlreadyKnown(Player const* bot, uint32_t rowSpellId);", TOWN_H)
        known = function(TOWN, "bool TrainerRowAlreadyKnown(Player const* bot, uint32_t rowSpellId)")
        self.assertIn("PlayerSpellTaughtByRow(rowSpellId)", known)
        self.assertIn("PetAbilityTaughtByRow(rowSpellId)", known)
        self.assertIn("PetKnowsOrHoldsHigher(bot->GetPet(), petSpell)", known)
        pet = function(TOWN, "bool PetKnowsOrHoldsHigher(Pet const* pet, uint32_t petSpellId)")
        self.assertIn("pet->HasSpell(petSpellId)", pet)
        self.assertIn("FindHunterPetLadder(", pet)
        self.assertIn("IsHigherRank(known, petSpellId)", pet)
        teach = function(TOWN, "bool CanTeachTrainerSpellFor(")
        self.assertIn("bool const known = TrainerRowAlreadyKnown(bot, spell.spellId);", teach)
        self.assertIn("PetAbilityTaughtByRow(spell.spellId) && !bot->GetPet()", teach)

    def test_refused_trainer_spell_npc_is_remembered_and_recorded(self):
        self.assertIn("bool TrainerSpellRefusalRemembered(Player const* bot, uint32_t npcEntry, uint32_t spellId);", TOWN_H)
        self.assertIn("constexpr long long kTrainerRefusalMemoryMs = 30LL * 60 * 1000;", TOWN)
        remember = function(TOWN, "void RememberTrainerRefusal(")
        self.assertIn("bot->GetGUID().GetCounter(), npcEntry, spellId", remember)
        self.assertIn("TrainerRefusalRevisionStore().fetch_add", remember)
        can = function(TOWN, "bool CanTeachTrainerSpell(")
        self.assertIn("TrainerSpellRefusalRemembered(bot, creature->GetEntry(), spell.spellId)", can)
        teach = function(TOWN, "bool TeachTrainerSpell(")
        self.assertIn('LogErrand("train-refused"', teach)
        self.assertIn("RememberTrainerRefusal(bot, creature->GetEntry(), spellId);", teach)

    def test_trainer_trip_lists_share_the_known_and_refusal_answers(self):
        read = function(TRAVEL, "TrainerRowFacts ReadRow(")
        self.assertIn("town::TrainerRowAlreadyKnown(bot, spell.spellId)", read)
        self.assertIn("town::TrainerSpellRefusalRemembered(bot, spell.entry, spell.spellId)", read)
        due = function(TRAVEL, "bool RowDueIgnoringMoney(")
        self.assertIn("town::TrainerRowAlreadyKnown(bot, row.spellId)", due)
        self.assertIn("town::TrainerSpellRefusalRemembered(bot, row.entry, row.spellId)", due)
        generic = function(TRAVEL, "TrainerStateKey GenericStateKey(")
        self.assertIn("town::PetSpellKnowledgeStamp(bot)", generic)
        self.assertIn("town::TrainerRefusalRevision()", generic)
        key = function(TRAVEL, "TrainerStateKey KeyOf(")
        self.assertIn("town::TrainerRefusalRevision()", key)

    def test_gather_search_backs_off_after_a_dropped_or_stale_result(self):
        self.assertIn("constexpr long long kGatherSearchBackoffMs = 60000;", PLAN)
        step = function(PLAN, "inline ProbeStep NextProbeStep(")
        self.assertIn("bool backoffActive = false", step)
        self.assertIn("if (backoffActive)\n        return ProbeStep::UseAnswer;", step)
        need = function(TRAVEL, "bool PurposeNeeded(")
        self.assertIn("long long retryAfterMs = 0;", TRAVEL[:TRAVEL.index("GatherProbeSlots()")])
        self.assertIn("slot.retryAfterMs = nowMs + kGatherSearchBackoffMs;", need)
        self.assertIn("bool const backoffActive = slot.retryAfterMs > nowMs;", need)
        self.assertIn("collectAllowed, backoffActive))", need)
        collect = need[need.index("case ProbeStep::Collect:"):need.index("case ProbeStep::Launch:")]
        self.assertIn("bool const answerKept = CollectedResultKept(held, ReaskAfterAreaFill(answer, areaKeysRead));", collect)
        self.assertIn("slot.retryAfterMs = answerKept ? 0 : nowMs + kGatherSearchBackoffMs;", collect)
        kept = function(PLAN, "inline bool CollectedResultKept(")
        self.assertIn("return held && !reaskAfterAreaFill;", kept)
        launch = need[need.index("case ProbeStep::Launch:"):need.index("case ProbeStep::UseAnswer:")]
        self.assertIn("slot.retryAfterMs = 0;", launch)

    def test_downtime_trainer_need_skips_remembered_refusals(self):
        need = function(DOWNTIME, "bool TrainerNeeded(Player* bot)")
        self.assertIn("if (town::TrainerSpellRefusalRemembered(bot, spawn.entry, spell.SpellId))", need)
        self.assertLess(need.index("TrainerSpellRefusalRemembered"), need.index("CanTeachTrainerSpellFor"))
        self.assertIn("town::CanTeachTrainerSpell(bot, trainer, spell, discount)", DOWNTIME)

    def test_follower_in_a_dungeon_runs_no_trainer_errand(self):
        # Automatic trainer errands are blocked for a bot with a real player master inside a dungeon or raid, matching
        # the travel and gathering-sweep rules (TravelInstancePolicy.h).
        guard = "ai::TravelSelectionBlockedByInstance(ai->HasRealPlayerMaster(), inInstance)"
        self.assertIn(guard, function(RPG_TRIGGERS, "bool RpgTrainTrigger::IsActive()"))
        self.assertIn(guard, function(TRAINER_ACTION, "bool TrainerAction::Execute(Event& event)"))
        self.assertIn('if (event.getSource() == "rpg action")', function(TRAINER_ACTION, "bool TrainerAction::Execute(Event& event)"))


if __name__ == "__main__":
    unittest.main()
