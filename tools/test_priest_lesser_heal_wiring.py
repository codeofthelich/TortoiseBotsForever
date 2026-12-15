"""A priest that knows any Heal rank picks it over Lesser Heal on its own.

The suppression is a multiplier, not an action gate: it only shapes
automatic selection while the bot knows any Heal rank (rank 1 at level 16:
2054, rank 2+ at level 22: 2055, 6063, 6064) and has the mana for the
cheapest Heal rank it knows (the heal action cuts the rank ladder at the mana
on hand before the cast check, on the party and self rows alike; a busy Heal
does not let Lesser Heal through). Explicit `do lesser heal` orders and the
below-the-cheapest-rank fallback still use Lesser Heal. The wand probe picks
the same spell the multiplier would allow through a shared helper.

Run: python3 -m unittest tools/test_priest_lesser_heal_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PRIEST = ROOT / "ai/playerbot/strategy/priest"


def body(path, start, end="\n}\n"):
    text = (PRIEST / path).read_text()
    section = text[text.index(start):]
    return section[:section.index(end) + len(end)]


class PriestLesserHealWiringTest(unittest.TestCase):
    def test_no_bespoke_isuseful_override(self):
        # The only isUseful on a heal is the shared form gate; suppressing
        # Lesser Heal stays the multiplier's job, never an action gate.
        actions = (PRIEST / "PriestActions.h").read_text()
        for name, base in (("CastLesserHealAction", "CastLesserHealActionBase"),
                           ("CastLesserHealOnPartyAction", "CastLesserHealOnPartyActionBase")):
            start = "class %s : public PriestFormGatedHeal<%s>" % (name, base)
            self.assertIn(start, actions, name)
            klass = actions[actions.index(start):]
            klass = klass[:klass.index("\n    };")]
            self.assertNotIn("isUseful", klass, name)

    def test_multiplier_registered_on_both_engines(self):
        for function in ("void PriestStrategy::InitCombatMultipliers",
                         "void PriestStrategy::InitNonCombatMultipliers"):
            section = body("PriestStrategy.cpp", function)
            self.assertIn("new PriestLesserHealMultiplier(ai)", section, function)
        self.assertIn("PriestLesserHealMultiplier", (PRIEST / "PriestMultipliers.h").read_text())

    def test_multiplier_prices_the_cheapest_heal_rank(self):
        source = (PRIEST / "PriestMultipliers.cpp").read_text()
        fn = source[source.index("bool ai::PriestShouldSuppressLesserHeal"):source.index("float PriestLesserHealMultiplier")]
        for rank in ("2054", "2055", "6063", "6064"):
            self.assertIn(rank, source)
        self.assertIn("kHealRanks", source)
        self.assertNotIn("kHealRank2Plus", source)
        # The cheap rank is priced: pricing the top rank let Lesser Heal win the whole band between the cheapest and
        # the top Heal rank (live 5-man: Lesser Heal rank 3 at 75 mana while Heal rank 1 at 155 was payable).
        self.assertIn("CheapestKnownHealRankCost", source)
        self.assertIn("TortoiseBots::spells::FirstRank", source)
        self.assertIn("TortoiseBots::spells::NextRank", source)
        self.assertIn("bot->HasSpell(id)", source)
        # Mana against a rank's price, never CanCastSpell("heal"), which also fails on a cast in progress or a cooldown
        # (walk 55: Durgrim cast Lesser Heal with Heal known).
        self.assertNotIn("->CanCastSpell(", source)
        self.assertIn('GetValue<uint32>("spell id", "heal")', fn)
        self.assertIn("sSpellMgr->GetSpellInfo(probedId, DIFFICULTY_NONE)", fn)
        # The price goes through the core's own power-cost calculation without a cast in flight.
        self.assertIn("TbSpellHelpers::PowerCost(info, bot)", source)
        self.assertIn("TbSpellHelpers::PowerCost(spellInfo, bot)", fn)
        self.assertIn("PriestSuppressLesserHeal(true, PriestProbedHealAffordable(cost, bot->GetPower(POWER_MANA)))", fn)
        self.assertIn('"lesser heal"', source)
        self.assertIn('"lesser heal on party"', source)

    def test_self_direct_heals_share_the_party_downrank(self):
        # Without this the self "heal" probes only the top rank, is refused at short mana, and the action-node chain
        # falls to the self Lesser Heal; the multiplier may then suppress that Lesser Heal while a cheaper Heal rank
        # is payable, leaving no self heal. The shaman self heals already use this shape (ShamanActions.h).
        actions = (PRIEST / "PriestActions.h").read_text()
        self.assertIn("class CastSelfDownrankHealAction : public HealPartyMemberAction", actions)
        for name in ("CastLesserHealActionBase", "CastHealActionBase",
                     "CastGreaterHealActionBase", "CastFlashHealActionBase"):
            start = "class %s : public CastSelfDownrankHealAction" % name
            self.assertIn(start, actions, name)
        self.assertIn('std::string GetTargetName() override { return "self target"; }', actions)

    def test_the_heal_action_can_probe_a_downranked_id(self):
        # "heal on party" clears a stale rank override first, then isUseful points it at a payable rank and isPossible
        # probes that id; without the override it keeps the name probe. The multiplier prices a rank of the same line.
        actions = (ROOT / "ai/playerbot/strategy/actions/GenericSpellActions.cpp").read_text()
        self.assertIn("ClearSpellIdOverride()", actions)
        spells = (ROOT / "ai/playerbot/PlayerbotAISpells.cpp").read_text()
        self.assertIn("CanCastSpell(aiObjectContext->GetValue<uint32>(\"spell id\", name)->Get(), target", spells)

    def test_wand_probe_uses_shared_helper(self):
        probe = body("PriestTriggers.cpp", "bestHeal = BetterWandSpellProbe")
        self.assertIn("PriestSlowHealProbeSpell(PriestShouldSuppressLesserHeal(ai))", probe)


if __name__ == "__main__":
    unittest.main()
