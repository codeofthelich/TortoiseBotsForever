"""Warrior raid rage wiring (walk-15 fix).

Piercing Howl was armed by any snare unit in spell range but cast on the
melee target, so a runner 25 yd out made the warrior Howl the tank's mob.
The snare rule splits in two: a Howl refused in a raid is useless (the
engine pushes alternatives only after an impossible or failed action, and
the Arms and Fury alternative is a 30-yd Hamstring walk), while a refusal
in a dungeon stays impossible so the Hamstring fallback runs. A raid Howl
that fails in execution after its probe passed stands the same fallback
down (isAlternativeAllowed): the movement facing gate refuses a cast that
passed the audit, and the Hamstring walk would leave the raid position.
Piercing Howl is a talent: a bot whose managed build predates the point
never learned it, so the action refuses it before the core check (no
NOT_KNOWN cast every tick) and the same gate keeps the raid refusal useless.
Mortal Strike was a debuff trigger (one cast per 10 s debuff, blocked by
another warrior). Rend (10 rage) re-applied on every trash target starved
the 30-rage main strike. The raid Whirlwind prerequisite danced into
Berserker Stance for a single target, and the Sweeping Strikes
multipliers still matched the old prerequisite name. Fury inherited the
Battle Stance out-of-combat row, costing a Battle/Berserker swap per
fight; Fury now rests in Berserker Stance and only the shared gear-stone
row comes from the base strategy.

The behaviour lives in WarriorRageGatePolicy.h / RaidSnarePolicy.h /
WarriorWwStancePolicy.h (pinned by the standalone policy tests); this pins
the action and trigger wiring.

Run: python3 -m unittest tools/test_warrior_raid_rage_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
WARRIOR = ROOT / "ai/playerbot/strategy/warrior"


def class_body(text, start):
    i = text.index(start)
    end = text.index("\n    };", i)
    return text[i:end]


def top_level_class_body(text, start):
    i = text.index(start)
    end = text.index("\n};", i)
    return text[i:end]


def function_body(text, signature):
    i = text.index(signature)
    end = text.index("\n}", i)
    return text[i:end]


class PiercingHowlWiringTest(unittest.TestCase):
    def setUp(self):
        self.actions = (WARRIOR / "WarriorActions.h").read_text()

    def test_gate_splits_useful_from_possible(self):
        self.assertNotIn("MELEE_DEBUFF_ACTION_R(CastPiercingHowlAction", self.actions)
        self.assertIn("class CastPiercingHowlAction : public CastMeleeDebuffSpellAction", self.actions)
        body = class_body(self.actions, "class CastPiercingHowlAction")
        useful = body.index("bool isUseful() override")
        possible = body.index("bool isPossible() override")
        refresh = body.index("bool RefreshHowl()")
        # A raid refusal must be useless: the engine pushes the node's
        # alternatives (Hamstring) only after an impossible or failed
        # action, so a raid keeps the cast check in isUseful. Outside a raid
        # the node stays useful for any refusal and isPossible dispatches the
        # Hamstring fallback, whose own checks decide the snare.
        self.assertIn("if (InRaid())", body[useful:possible])
        self.assertIn("CastMeleeDebuffSpellAction::isUseful() && Gate() == HowlGate::Cast", body[useful:possible])
        # A raid Howl that only fails in isPossible would still push the
        # Hamstring alternative and its reach walk, so the raid usefulness
        # check carries the cast check too.
        self.assertIn("CastMeleeDebuffSpellAction::isPossible()", body[useful:possible])
        self.assertIn("return true;", body[useful:possible])
        self.assertIn("if (!CastMeleeDebuffSpellAction::isUseful())", body[possible:refresh])
        self.assertIn("CastMeleeDebuffSpellAction::isPossible() && Gate() == HowlGate::Cast",
                      body[possible:])
        # The row is armed by the runner the snare unit picks, and Gate is
        # the only reader of that pick: the action's target (below) is the
        # same unit, never the current combat target.
        self.assertEqual(body.count('"snare target", "hamstring"'), 1)
        self.assertIn('std::string GetTargetName() override { return "snare target"; }', body)
        self.assertIn('std::string GetTargetQualifier() override { return "hamstring"; }', body)
        self.assertIn('std::string GetReachActionName() override { return ""; }', body)
        # The spell's 10-yd area is the reach the runner must satisfy, not
        # the melee reach of the current target.
        self.assertIn("range = PIERCING_HOWL_RADIUS_YD;", body)
        gate = body.index("HowlGate Gate()")
        self.assertIn('"snare target", "hamstring"', body[gate:])
        self.assertIn("GetDistance2d(bot, snare)", body[gate:])
        # "||" keeps TIMED_FLEEING_MOTION_TYPE from satisfying this alone.
        self.assertIn("GetCurrentMovementGeneratorType() == FLEEING_MOTION_TYPE ||", body[gate:])
        self.assertIn("InRaid()", body[gate:])
        inraid = body.index("bool InRaid() const")
        self.assertIn("isRaidGroup()", body[inraid:gate])

    def test_a_warrior_without_the_talent_never_casts_it(self):
        body = class_body(self.actions, "class CastPiercingHowlAction")
        useful = body.index("bool isUseful() override")
        possible = body.index("bool isPossible() override")
        refresh = body.index("bool RefreshHowl()")
        knows = body.index("bool KnowsHowl()")
        gate = body.index("HowlGate Gate()")
        # The Howl is a talent: a bot provisioned on an older managed build
        # already spent all its points and never learned it. isPossible
        # refuses before the base core check, so no doomed NOT_KNOWN cast is
        # logged every tick.
        self.assertIn("if (!RefreshHowl())", body[possible:refresh])
        # isUseful resolves the id for the base area guard but never refuses
        # an unknown talent outside a raid: a useless isUseful drops the node
        # without its alternatives, taking the dungeon Hamstring fallback with
        # it. isPossible is the only refusal there (impossible).
        self.assertNotIn("if (!RefreshHowl())", body[useful:possible])
        self.assertIn("RefreshHowl();", body[useful:possible])
        # The knowledge check reads the spellbook, never the cached
        # "spell id" value, so a talent taught by a live reset is seen on the
        # tick it lands.
        self.assertIn("ChatHelper::SpellIds(", body[knows:gate])
        self.assertIn("bot->HasSpell(id)", body[knows:gate])
        # A cached zero is dropped before the id is resolved, and the base
        # usefulness check (whose area guard reads the action's id and runs
        # before isPossible) already sees the real spell.
        self.assertIn('GetValue<uint32>("spell id", "piercing howl")->Reset()', body[refresh:knows])
        # The gate gets the same knowledge, so a raid refusal stays useless
        # (no Hamstring walk) while a dungeon refusal falls back to Hamstring.
        self.assertIn("KnowsHowl()", body[gate:])

    def test_action_is_registered(self):
        ctx = (WARRIOR / "WarriorAiObjectContext.cpp").read_text()
        self.assertIn('creators["piercing howl"] = [](PlayerbotAI* ai) { return new CastPiercingHowlAction(ai); }', ctx)


class RaidHowlFallbackDispatchTest(unittest.TestCase):
    """A raid Howl refused by execution never queues the Hamstring walk.

    The usefulness and possibility probes can both pass and Execute can
    still refuse the cast: CastSpell defers a cast that needs a turn while
    the bot moves without a real player master. The engine pushed the node's
    alternatives unconditionally, so the Howl's Hamstring alternative then
    walked toward the runner. The action stands the fallback down in a raid;
    a dungeon keeps it.
    """

    def test_engine_asks_the_action_before_alternatives(self):
        engine = (ROOT / "ai/playerbot/strategy/Engine.cpp").read_text()
        # Both refusals dispatch a node's alternatives; each asks first.
        self.assertEqual(engine.count("MultiplyAndPush(actionNode->getAlternatives()"), 2)
        self.assertEqual(engine.count("if (action->isAlternativeAllowed())"), 2)
        for anchor in ("RecordFailure(action, event, ACTION_RESULT_FAILED);",
                       "RecordFailure(action, event, ACTION_RESULT_IMPOSSIBLE);"):
            i = engine.index(anchor)
            self.assertIn("if (action->isAlternativeAllowed())", engine[i:i + 200])
        # The reaction queue dispatches alternatives through the same rule.
        reaction = (ROOT / "ai/playerbot/strategy/ReactionEngine.cpp").read_text()
        self.assertIn("if (reaction->isAlternativeAllowed())", reaction)
        self.assertIn("MultiplyAndPush(reactionNode->getAlternatives()", reaction)

    def test_every_other_action_keeps_its_fallback(self):
        action = (ROOT / "ai/playerbot/strategy/Action.h").read_text()
        self.assertIn("virtual bool isAlternativeAllowed() { return true; }", action)

    def test_raid_howl_refuses_the_fallback(self):
        actions = (WARRIOR / "WarriorActions.h").read_text()
        body = class_body(actions, "class CastPiercingHowlAction")
        self.assertIn("bool isAlternativeAllowed() override { return HowlFallbackAllowed(InRaid()); }",
                      body)
        policy = (ROOT / "ai/playerbot/policy/combat/RaidSnarePolicy.h").read_text()
        i = policy.index("inline bool HowlFallbackAllowed(bool inRaidGroup)")
        self.assertIn("return !inRaidGroup;", policy[i:i + 300])


class RendRageGateWiringTest(unittest.TestCase):
    def test_rend_gates_on_the_main_strike_pool(self):
        actions = (WARRIOR / "WarriorActions.h").read_text()
        body = class_body(actions, "class CastRendAction")
        self.assertIn("ShouldRendForDps(", body)
        self.assertIn('ai->HasSpell("mortal strike")', body)
        self.assertIn('ai->HasSpell("bloodthirst")', body)
        # Tanks keep the unconditional row (TankWarriorStrategy): the bypass
        # must stay or a tank's Razor Hill rotation loses its only Rend.
        self.assertIn("IsTank(bot)", body)


class MortalStrikeTriggerWiringTest(unittest.TestCase):
    def test_trigger_is_can_cast_not_debuff(self):
        triggers = (WARRIOR / "WarriorTriggers.h").read_text()
        self.assertNotIn("DEBUFF_TRIGGER(MortalStrikeDebuffTrigger", triggers)
        self.assertIn('SpellCanBeCastedTrigger(ai, "mortal strike")', triggers)

    def test_trigger_registered_under_same_name(self):
        ctx = (WARRIOR / "WarriorAiObjectContext.cpp").read_text()
        self.assertIn('creators["mortal strike"] = [](PlayerbotAI* ai) { return new MortalStrikeTrigger(ai); };', ctx)


class WhirlwindRaidDanceWiringTest(unittest.TestCase):
    def setUp(self):
        self.actions = (WARRIOR / "WarriorActions.h").read_text()
        self.arms = (WARRIOR / "ArmsWarriorStrategy.cpp").read_text()

    def test_prereq_passes_raid_and_melee_density(self):
        body = class_body(self.actions, "class CastBerserkerStanceForWhirlwindAction")
        self.assertIn('"melee light aoe"', body)
        self.assertIn("isRaidGroup", body)
        self.assertIn("ShouldWhirlwindStanceDance(", body)

    def test_sweeping_strikes_multipliers_match_the_action_gate(self):
        for name in ("WarriorSweepingStrikesPveMultiplier",
                     "WarriorSweepingStrikesRaidMultiplier",
                     "WarriorSweepingStrikesPvpMultiplier"):
            mult = top_level_class_body(self.arms, "class %s" % name)
            self.assertIn('"melee medium aoe"', mult)
            self.assertIn('HasAura("battle stance"', mult)


class ArmsHowlFallbackWiringTest(unittest.TestCase):
    def test_howl_falls_back_to_hamstring_not_a_taunt(self):
        arms = (WARRIOR / "ArmsWarriorStrategy.cpp").read_text()
        self.assertIn('ACTION_NODE_A(piercing_howl, "piercing howl", "hamstring")', arms)
        self.assertNotIn('"piercing howl", "mocking blow"', arms)


class FuryRestStanceWiringTest(unittest.TestCase):
    def setUp(self):
        self.fury = (WARRIOR / "FuryWarriorStrategy.cpp").read_text()
        self.warrior = (WARRIOR / "WarriorStrategy.cpp").read_text()

    def test_fury_noncombat_rests_in_berserker(self):
        # The shared warrior non-combat row put every warrior in Battle
        # Stance, so a Fury warrior paid a Battle/Berserker swap per fight
        # (walk 16: Wink 14 + 14 over 11 fights). Fury rests in Berserker.
        body = function_body(self.fury,
            "void FuryWarriorBuffStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)")
        self.assertNotIn("WarriorBuffStrategy::InitNonCombatTriggers(triggers)", body)
        self.assertIn("BuffStrategy::InitNonCombatTriggers(triggers)", body)
        self.assertIn("InitNonCombatSharedTriggers(triggers)", body)
        self.assertIn('"berserker stance"', body)

    def test_warrior_noncombat_keeps_battle_stance_and_shared_rows(self):
        # Arms and Protection keep the base row (battle stance plus the
        # gear stone); only the stance row moved out of the shared helper.
        body = function_body(self.warrior,
            "void WarriorBuffStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)")
        self.assertIn('"battle stance"', body)
        self.assertIn("InitNonCombatSharedTriggers(triggers)", body)
        shared = function_body(self.warrior,
            "void WarriorBuffStrategy::InitNonCombatSharedTriggers(std::list<TriggerNode*>& triggers)")
        self.assertIn('"apply stone"', shared)


if __name__ == "__main__":
    unittest.main()
