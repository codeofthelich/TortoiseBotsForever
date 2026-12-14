#!/usr/bin/env python3
"""Wiring test: the paladin protection action casts Blessing of Protection, not a non-Forever name.

"hand of protection" has no spell on Forever, so the action never resolved and Blessing of Protection was never cast
(issue #1065). This pins the action name, the victim-escape word, the spell-id row and the absence of the old name.
"""
import csv
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PALADIN_ACTIONS = (ROOT / "ai/playerbot/strategy/paladin/PaladinActions.h").read_text(encoding="utf-8")
PALADIN_STRATEGY = (ROOT / "ai/playerbot/strategy/paladin/PaladinStrategy.cpp").read_text(encoding="utf-8")
HOLY_STRATEGY = (ROOT / "ai/playerbot/strategy/paladin/HolyPaladinStrategy.cpp").read_text(encoding="utf-8")
VICTIM_ESCAPE = (ROOT / "ai/playerbot/VictimEscapePolicy.h").read_text(encoding="utf-8")
SPELL_IDS = ROOT / "forever/data/waterys/forever-spell-ids.csv"
OLD_NAME = "hand of protection"
NEW_NAME = "blessing of protection"
BOP_IDS = {"1022", "5599", "10278"}


def paladin_row(name):
    with SPELL_IDS.open(encoding="utf-8", newline="") as fh:
        for row in csv.DictReader(fh):
            if row["class"] == "paladin" and row["tb_spell_name"] == name:
                return row
    return None


class BlessingOfProtectionWiringTest(unittest.TestCase):
    def test_paladin_action_uses_forever_name(self):
        match = re.search(r'CastBlessingOfProtectionOnPartyAction\(PlayerbotAI\* ai\) : CastProtectSpellAction\(ai, "([^"]+)"\)',
                          PALADIN_ACTIONS)
        self.assertIsNotNone(match, "CastBlessingOfProtectionOnPartyAction no longer passes a spell name")
        self.assertEqual(match.group(1), NEW_NAME)

    def test_target_is_one_shared_value(self):
        # #1082: the action, the reach step and the trigger all read the one "blessing of protection target" value.
        self.assertIn('virtual std::string GetTargetName() override { return "blessing of protection target"; }', PALADIN_ACTIONS)
        bop = PALADIN_ACTIONS[PALADIN_ACTIONS.index("class CastBlessingOfProtectionOnPartyAction"):PALADIN_ACTIONS.index("class UpdatePaladinPveStrategiesAction")]
        self.assertNotIn("GetTarget() override", bop)         # the target comes from the value, not a local pick
        self.assertIn("creators[\"blessing of protection target\"]", (ROOT / "ai/playerbot/strategy/values/ValueContext.h").read_text(encoding="utf-8"))
        self.assertIn("BlessingOfProtectionTargetTrigger", (ROOT / "ai/playerbot/strategy/triggers/TriggerContext.h").read_text(encoding="utf-8"))

    def test_value_rule(self):
        value = (ROOT / "ai/playerbot/strategy/values/PartyMemberToHeal.cpp").read_text(encoding="utf-8")
        start = value.index("Unit* BlessingOfProtectionTarget::Calculate()")
        body = value[start:value.index("Unit* PartyMemberToProtect::Calculate()")]
        # Round 4: the tank predicate and the encounter vetoes are the boss-escape path's own functions.
        self.assertIn("IsProtectedTankMember(ai, victimPlayer)", body)
        self.assertIn("ProtectionVetoedByEncounter(ai, victimPlayer)", body)
        self.assertNotIn("ai->IsTank(", body)                 # no second, narrower tank test
        self.assertIn('ai->HasAura("forbearance", victim)', body)
        self.assertIn("IsWithinLOSInMap(bot, victim)", body)   # castable now: sight, same floor, range
        self.assertIn("zDelta", body)
        self.assertIn('ai->HasAura("blessing of protection", victim)', body)   # the cast would refuse a blessed victim
        self.assertIn("PickBopTarget(candidates)", body)
        self.assertNotIn("pVictim == bot", body)              # the caster is a candidate

    def test_target_reads_member_attackers_health_first(self):
        # #1118: the target walks the group's members and reads each member's own attackers, so an ally beaten by a
        # creature the "possible attack targets" list leaves out is still seen; the health gate comes before any
        # LOS/veto read, so no per-member cost is paid for a member that is not in danger.
        value = (ROOT / "ai/playerbot/strategy/values/PartyMemberToHeal.cpp").read_text(encoding="utf-8")
        start = value.index("Unit* BlessingOfProtectionTarget::Calculate")
        body = value[start:value.index("Unit* PartyMemberToProtect::Calculate")]
        self.assertNotIn("possible attack targets", body)
        self.assertIn("GetMemberSlots()", body)
        self.assertIn("getAttackers()", body)
        self.assertLess(body.index("kBopProtectHealthPct"), body.index("IsWithinLOSInMap"))
        self.assertLess(body.index("kBopProtectHealthPct"), body.index("ProtectionVetoedByEncounter"))
        # A member in another instance of the same map has the same map id but another map object, and that object's
        # attacker set belongs to that map's thread: the guard must compare the map pointer before any such read.
        self.assertNotIn("GetMapId() != bot->GetMapId()", body)
        self.assertIn("GetMap() != bot->GetMap()", body)
        self.assertLess(body.index("GetMap() != bot->GetMap()"), body.index("getAttackers()"))
        self.assertLess(body.index("GetMap() != bot->GetMap()"), body.index("ProtectionVetoedByEncounter"))

    def test_both_paths_share_the_tank_predicate_and_vetoes(self):
        escape = (ROOT / "forever/src/slice/SliceVictimEscape.cpp").read_text(encoding="utf-8")
        policy = VICTIM_ESCAPE
        # The predicate: role OR marked Main Tank OR marked Main Assist OR the run's lead tank, defined once.
        self.assertIn("inline bool IsProtectedTank(bool roleTank, bool markedMainTank, bool markedMainAssist, bool runLeadTank)", policy)
        impl = escape[escape.index("bool IsProtectedTankMember(PlayerbotAI* ai, Player* member)"):escape.index("bool ProtectionVetoedByEncounter")]
        for needle in ("GroupMainTankGuidCompat", "GroupMainAssistGuidCompat", '"main tank"', "PlayerbotAI::IsTank(member)"):
            self.assertIn(needle, impl)
        # An offline threat reference is no successor: the core never picks it as the victim.
        self.assertIn("!ref->IsAvailable()", escape)   # the core selects with IsAvailable (suppressed refs stay pickable)
        self.assertNotIn("IsOnline()", escape)
        # The boss-escape path no longer tests the bare role.
        self.assertNotIn("PlayerbotAI::IsTank(victim)", escape)
        self.assertNotIn("PlayerbotAI::IsTank(player)", escape)
        self.assertNotIn("PlayerbotAI::IsTank(member)", escape.replace(impl, ""))
        self.assertIn("IsProtectedTankMember(ai, victim)", escape)
        # The veto is one policy function, read by VictimEscapeAllowed and by the ordinary selector.
        self.assertIn("VictimEscapeEncounterVeto(guards)", policy)
        self.assertIn("return VictimEscapeEncounterVeto(guards);", escape)

    def test_cast_rechecks_the_cached_target(self):
        bop = PALADIN_ACTIONS[PALADIN_ACTIONS.index("class CastBlessingOfProtectionOnPartyAction"):PALADIN_ACTIONS.index("class UpdatePaladinPveStrategiesAction")]
        self.assertIn("ProtectionTargetStillAllowed(ai, target)", bop)
        escape = (ROOT / "forever/src/slice/SliceVictimEscape.cpp").read_text(encoding="utf-8")
        recheck = escape[escape.index("bool ProtectionTargetStillAllowed"):escape.index("bool ProtectionVetoedByEncounter")]
        self.assertIn("BopTargetAllowed(candidate)", recheck)       # the selector's one eligibility rule
        self.assertIn('ai->HasAura("forbearance", player)', recheck)   # a Forbearance self-buff landed after the pick
        self.assertNotIn("player->GetHealthPct() <= kBopProtectHealthPct", recheck)  # no second health rule
        self.assertIn('"blessing of protection target")->Reset()', bop)

    def test_every_spec_gets_the_one_row(self):
        # The base class kit carries the protection row for Holy, Protection and Retribution; the spec kits do not
        # duplicate it (a duplicate would queue the same cast twice).
        base = PALADIN_STRATEGY[PALADIN_STRATEGY.index("void PaladinStrategy::InitCombatTriggers"):
                                PALADIN_STRATEGY.index("void PaladinStrategy::InitNonCombatTriggers")]
        self.assertIn('"blessing of protection target"', base)
        self.assertIn('NextAction("blessing of protection on party", ACTION_CRITICAL_HEAL)', base)
        holy = HOLY_STRATEGY[HOLY_STRATEGY.index("void HolyPaladinStrategy::InitCombatTriggers"):
                             HOLY_STRATEGY.index("void HolyPaladinStrategy::InitNonCombatTriggers")]
        self.assertNotIn('"blessing of protection target"', holy)
        offheal = PALADIN_STRATEGY[PALADIN_STRATEGY.index("void PaladinOffhealStrategy::InitCombatTriggers"):
                                   PALADIN_STRATEGY.index("void PaladinOffhealStrategy::InitNonCombatTriggers")]
        self.assertNotIn('"blessing of protection target"', offheal)

    def test_paladin_rows_use_the_bop_trigger(self):
        for rel in ("ai/playerbot/strategy/paladin/GenericPaladinStrategy.cpp",
                    "ai/playerbot/strategy/paladin/PaladinStrategy.cpp"):
            text = (ROOT / rel).read_text(encoding="utf-8")
            self.assertIn('"blessing of protection target"', text, rel)
            self.assertNotIn('"protect party member"', text, rel)

    def test_victim_escape_word_uses_forever_name(self):
        self.assertIn('case VictimEscape::AskProtection: return "%s";' % NEW_NAME, VICTIM_ESCAPE)

    def test_old_name_is_gone_from_code(self):
        for path in (ROOT / "ai/playerbot/strategy/paladin/PaladinActions.h", ROOT / "ai/playerbot/VictimEscapePolicy.h"):
            self.assertNotIn(OLD_NAME, path.read_text(encoding="utf-8").lower(), path.name)

    def test_spell_id_row_points_at_blessing_of_protection(self):
        row = paladin_row(NEW_NAME)
        self.assertIsNotNone(row, "no paladin row for %s" % NEW_NAME)
        self.assertEqual(row["status"], "OK")
        self.assertEqual(row["forever_rank1_id"], "1022")
        self.assertEqual(set(row["forever_all_rank_ids"].split(";")), BOP_IDS)

    def test_old_name_row_is_gone(self):
        self.assertIsNone(paladin_row(OLD_NAME))
        with SPELL_IDS.open(encoding="utf-8", newline="") as fh:
            for row in csv.DictReader(fh):
                if row["class"] == "paladin":
                    self.assertNotEqual(row["forever_rank1_id"], "66", row["tb_spell_name"])


if __name__ == "__main__":
    unittest.main()
