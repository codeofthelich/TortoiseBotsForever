#!/usr/bin/env python3
"""Wiring pins for the healer rest-first order.

The pure rule is ai/playerbot/policy/heal/HealerRestPolicy.h
(tools/test_healer_rest_policy.cpp). These pins prove the live engine
attaches it to every healer's out-of-combat top-up bands and keeps the
class-specific fallbacks in the right order:
  * HealthTriggers.cpp includes the policy, defines HealerRestDefersTopUp and
    gates the medium and almost-full self/party health triggers (the low and
    critical triggers are untouched so danger heals immediately);
  * HighManaTrigger reads the policy's shared drink start line;
  * the priest's combat-only Renew top-up row is gated too;
  * the paladin's non-combat medium band prefers Holy Light with Flash of
    Light as the fallback;
  * the priest suppresses Lesser Heal once any Heal rank is known (rank 1 at
    level 16 included), keeping Lesser Heal as the no-Heal/low-mana fallback;
  * the restoration shaman has a non-combat party low-health row.

Run:
  python3 -m unittest forever/tools/test_healer_rest_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


def function_body(text, start):
    i = text.index(start)
    open_brace = text.index("{", i)
    depth = 0
    for pos in range(open_brace, len(text)):
        if text[pos] == "{":
            depth += 1
        elif text[pos] == "}":
            depth -= 1
            if depth == 0:
                return text[open_brace:pos + 1]
    raise AssertionError("unbalanced braces for %s" % start)


class HealerRestWiringTest(unittest.TestCase):
    def test_pure_policy_and_health_triggers(self):
        policy = read("ai/playerbot/policy/heal/HealerRestPolicy.h")
        self.assertIn("HealerShouldRestBeforeTopUp", policy)
        self.assertIn("HealerRestWanted", policy)
        self.assertIn("HealerRestStartManaPct", policy)
        self.assertIn("!state.hasDrink && !state.drinkingNow", policy)

        header = read("ai/playerbot/strategy/triggers/HealthTriggers.h")
        self.assertIn("bool HealerRestDefersTopUp(PlayerbotAI* ai);", header)
        for cls in ("MediumHealthTrigger", "AlmostFullHealthTrigger",
                    "PartyMemberMediumHealthTrigger", "PartyMemberAlmostFullHealthTrigger"):
            start = "class %s" % cls
            piece = header[header.index(start):]
            piece = piece[:piece.index("\n    };")]
            self.assertIn("bool IsActive() override;", piece, cls)

        source = read("ai/playerbot/strategy/triggers/HealthTriggers.cpp")
        self.assertIn('#include "playerbot/policy/heal/HealerRestPolicy.h"', source)
        self.assertIn('#include "playerbot/SurvivePolicy.h"', source)
        self.assertIn("bool ai::HealerRestDefersTopUp(PlayerbotAI* ai)", source)
        wire = source[source.index("bool ai::HealerRestDefersTopUp"):source.index("float HealthInRangeTrigger::GetValue()")]
        for needle in (
            "ai->ContainsStrategy(STRATEGY_TYPE_HEAL)",
            "bot->GetMaxPower(POWER_MANA) > 0",
            'GetValue<uint8>("mana", "self target")',
            "ai->HasSeatedMeal(true)",
            'GetValue<bool>("drink unfinished")',
            "DrinkStopManaPct(ai->HasCheat(BotCheatMask::item), sPlayerbotAIConfig.almostFullHealth)",
            "MealGateHolds(ai)",
            "PartyMemberInRealCombat(bot)",
            "PartyMemberBelowLowHealth(bot)",
            'GetValue<bool>("should drink")',
            'GetValue<std::list<Item*>>("inventory items", "drink")',
            "state.hasDrink = state.drinkingNow || ai->HasCheat(BotCheatMask::item) ||",
            "return HealerShouldRestBeforeTopUp(state);",
        ):
            self.assertIn(needle, wire)
        # Danger rows stay ungated.
        for name in ("PartyMemberLowHealthTrigger::IsActive",
                     "LowHealthTrigger::IsActive",
                     "CriticalHealthTrigger::IsActive"):
            self.assertNotIn("::" + name + "()", source)

    def test_gate_covers_medium_and_almost_full_but_not_critical_or_low(self):
        source = read("ai/playerbot/strategy/triggers/HealthTriggers.cpp")
        for start in (
                "bool MediumHealthTrigger::IsActive()",
                "bool AlmostFullHealthTrigger::IsActive()",
                "bool PartyMemberMediumHealthTrigger::IsActive()",
                "bool PartyMemberAlmostFullHealthTrigger::IsActive()"):
            body = function_body(source, start)
            self.assertIn("HealerRestDefersTopUp(ai)", body, start)
        for start in (
                "bool PartyMemberLowHealthTrigger::IsActive()",
                "bool PartyMemberCriticalHealthTrigger::IsActive()"):
            self.assertNotIn(start, source)

    def test_high_mana_shares_start_line(self):
        source = read("ai/playerbot/strategy/triggers/GenericTriggers.cpp")
        self.assertIn('#include "playerbot/policy/heal/HealerRestPolicy.h"', source)
        body = function_body(source, "bool HighManaTrigger::IsActive()")
        self.assertIn("HealerRestStartManaPct", body)
        self.assertNotIn("< 65", body)

    def test_tank_renew_topup_waits_for_drink(self):
        source = read("ai/playerbot/strategy/priest/PriestTriggers.cpp")
        body = function_body(source, "bool TankRenewTrigger::IsActive()")
        self.assertIn("HealerRestDefersTopUp(ai)", body)

    def test_priest_suppresses_lesser_heal_once_any_heal_rank_is_known(self):
        source = read("ai/playerbot/strategy/priest/PriestMultipliers.cpp")
        for rank in ("2054", "2055", "6063", "6064"):
            self.assertIn(rank, source)
        self.assertIn("kHealRanks", source)
        self.assertNotIn("kHealRank2Plus", source)

    def test_paladin_noncombat_medium_prefers_efficient_holy_light(self):
        source = read("ai/playerbot/strategy/paladin/HolyPaladinStrategy.cpp")
        body = source[source.index("void HolyPaladinStrategy::InitNonCombatTriggers"):]
        body = body[:body.index("\n}\n")]
        for trigger, efficient, fallback in (
                ('"medium health"', "holy light", "flash of light"),
                ('"party member medium health"', "holy light on party", "flash of light on party")):
            row = body[body.index(trigger):]
            row = row[:row.index("NULL")]
            self.assertIn('new NextAction("%s", ACTION_HIGH)' % efficient, row)
            self.assertIn('new NextAction("%s", ACTION_HIGH - 1)' % fallback, row)
            self.assertLess(row.index(efficient), row.index(fallback))

    def test_shaman_noncombat_low_band_present(self):
        source = read("ai/playerbot/strategy/shaman/RestorationShamanStrategy.cpp")
        body = source[source.index("void RestorationShamanStrategy::InitNonCombatTriggers"):]
        body = body[:body.index("\n}\n")]
        self.assertIn('"party member low health"', body)
        self.assertIn('new NextAction("healing wave on party", ACTION_HIGH)', body)


if __name__ == "__main__":
    unittest.main()
