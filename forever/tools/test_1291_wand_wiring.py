"""Issue #1291: wand casters (priest, mage, warlock) use the wand as filler and below the wand-mana threshold.

The rules are pure (ai/playerbot/WandPolicy.h: WandLowMana, FinishWithWand,
WandSuppressesNuke) and tools/test_wand_policy.cpp exercises them standalone.
This pins the live wiring: the class strategies carry the new trigger rows,
the trigger classes are registered, the wand-mana multiplier suppresses
mana-costing damage (not heals, shields, buffs or crowd control), and the
healer reserve replaces the hard 5% line in HealerWandAllowed.

Run: python3 -m unittest forever/tools/test_1291_wand_wiring.py
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
STRATEGY = ROOT / "ai/playerbot/strategy"
TRIGGERS_CPP = (STRATEGY / "triggers/GenericTriggers.cpp").read_text()
TRIGGERS_H = (STRATEGY / "triggers/GenericTriggers.h").read_text()
TRIGGER_CONTEXT = (STRATEGY / "triggers/TriggerContext.h").read_text()
CLASS_STRATEGY = (STRATEGY / "generic/ClassStrategy.cpp").read_text()
CLASS_STRATEGY_H = (STRATEGY / "generic/ClassStrategy.h").read_text()
PRIEST_STRATEGY = (STRATEGY / "priest/PriestStrategy.cpp").read_text()
SHADOW_STRATEGY = (STRATEGY / "priest/ShadowPriestStrategy.cpp").read_text()
MAGE_STRATEGY = (STRATEGY / "mage/MageStrategy.cpp").read_text()
WARLOCK_STRATEGY = (STRATEGY / "warlock/WarlockStrategy.cpp").read_text()
SPELL_ACTIONS = (STRATEGY / "actions/GenericSpellActions.cpp").read_text()
AI_SPELLS = (ROOT / "ai/playerbot/PlayerbotAISpells.cpp").read_text()
PRIEST_ACTIONS = (STRATEGY / "priest/PriestActions.cpp").read_text()
PRIEST_TRIGGERS = (STRATEGY / "priest/PriestTriggers.cpp").read_text()
CONFIG_CPP = (ROOT / "ai/playerbot/PlayerbotAIConfig.cpp").read_text()
CONFIG_H = (ROOT / "ai/playerbot/PlayerbotAIConfig.h").read_text()
WAND_POLICY = (ROOT / "ai/playerbot/WandPolicy.h").read_text()
SLICE_GENERATOR = (ROOT / "forever/tools/slice_gen_context.py").read_text()
SLICE_CONTEXT = (ROOT / "forever/src/slice/SliceAiObjectContext.cpp").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class WandWiringTest(unittest.TestCase):
    def test_pure_policy_test(self):
        if shutil.which("g++") is None:
            self.skipTest("no g++")
        build = pathlib.Path(tempfile.mkdtemp(prefix="tbf1291-"))
        try:
            exe = build / "test_wand_policy"
            built = subprocess.run(
                ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra",
                 str(ROOT / "tools/test_wand_policy.cpp"), "-o", str(exe)],
                capture_output=True, text=True, timeout=120)
            self.assertEqual(0, built.returncode, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(0, ran.returncode, ran.stdout + ran.stderr)
            self.assertIn("checks passed", ran.stdout)
        finally:
            shutil.rmtree(build, ignore_errors=True)

    def test_threshold_config_key(self):
        self.assertIn('config.GetIntDefault("AiPlayerbot.HealerWandManaPct", 15)', CONFIG_CPP)
        self.assertIn("uint32 healerWandManaPct;", CONFIG_H)
        self.assertIn("sPlayerbotAIConfig.lowMana, sPlayerbotAIConfig.healerWandManaPct", TRIGGERS_CPP)
        self.assertIn("sPlayerbotAIConfig.lowMana, sPlayerbotAIConfig.healerWandManaPct", CLASS_STRATEGY)

    def test_strategies_use_new_triggers(self):
        for text in (MAGE_STRATEGY, SHADOW_STRATEGY, WARLOCK_STRATEGY, PRIEST_STRATEGY):
            self.assertRegex(text, r'"wand low mana",\s*NextAction::array\(0, new NextAction\("shoot", ACTION_NORMAL\)')
            self.assertRegex(text, r'"finish with wand",\s*NextAction::array\(0, new NextAction\("shoot", ACTION_NORMAL\)')
            self.assertNotRegex(text, r'"no mana",\s*NextAction::array\(0, new NextAction\("shoot"')

    def test_trigger_classes_registered(self):
        self.assertIn("class WandLowManaTrigger : public Trigger", TRIGGERS_H)
        self.assertIn("class FinishWithWandTrigger : public Trigger", TRIGGERS_H)
        self.assertIn("bool WandLowManaTrigger::IsActive()", TRIGGERS_CPP)
        self.assertIn("bool FinishWithWandTrigger::IsActive()", TRIGGERS_CPP)
        self.assertIn('creators["wand low mana"] = [](PlayerbotAI* ai) { return new WandLowManaTrigger(ai); };', TRIGGER_CONTEXT)
        self.assertIn('creators["finish with wand"] = [](PlayerbotAI* ai) { return new FinishWithWandTrigger(ai); };', TRIGGER_CONTEXT)
        # The live server runs the slice build, whose generated registry
        # replaces TriggerContext.h: both keys must be in the generator and
        # the generated SliceAiObjectContext.cpp or neither shoot row fires.
        for key, cls in (("wand low mana", "WandLowManaTrigger"), ("finish with wand", "FinishWithWandTrigger")):
            self.assertIn(key, SLICE_GENERATOR)
            self.assertIn('creators["%s"] = [](PlayerbotAI* ai) { return new %s(ai); };' % (key, cls), SLICE_CONTEXT)
        low = body(TRIGGERS_CPP, "bool WandLowManaTrigger::IsActive()")
        self.assertIn("HasWandEquipped(bot)", low)
        self.assertIn("WandLowMana(", low)
        self.assertIn("WandShouldStartShoot(wandMode, true, IsWandAutoRepeatRunning(bot))", low)
        finish = body(TRIGGERS_CPP, "bool FinishWithWandTrigger::IsActive()")
        self.assertIn("bot->GetGroup()", finish)
        self.assertIn("WandAverageDamage(bot)", finish)
        self.assertIn("WandShouldStartShoot(wandMode, true, IsWandAutoRepeatRunning(bot))", finish)

    def test_multiplier_vetoes_only_mana_damage(self):
        self.assertIn("void ClassStrategy::InitCombatMultipliers(std::list<Multiplier*>& multipliers)", CLASS_STRATEGY)
        self.assertIn("new WandManaMultiplier(ai)", CLASS_STRATEGY)
        self.assertIn("class WandManaMultiplier : public Multiplier", CLASS_STRATEGY_H)
        fn = body(CLASS_STRATEGY, "float WandManaMultiplier::GetValue(Action* action)")
        for needle in ("IsWandCasterClass", "HasWandEquipped", "WandLowMana(", "FinishWithWand(",
                       "ManaDamageSpell(", "CastHealingSpellAction", "CastShootAction",
                       "WandCanShootTarget(", "WandSuppressesNuke("):
            self.assertIn(needle, fn)
        helper = body(CLASS_STRATEGY, "bool WandCanShootTarget(PlayerbotAI* ai, Player* bot, Unit* target)")
        for needle in ("HasWandEquipped(bot)", "IsWithinLOSInMap", "SpellInCastReach", "WandCanShoot("):
            self.assertIn(needle, helper)
        self.assertNotIn('GetAction("shoot")', fn)
        self.assertNotIn("IsPossible()", fn)
        self.assertIn("WandSuppressesNuke(lowMana, finish, true, wandCanShoot)", fn)
        self.assertIn("SPELL_EFFECT_SCHOOL_DAMAGE", CLASS_STRATEGY)
        self.assertIn("SPELL_AURA_PERIODIC_DAMAGE", CLASS_STRATEGY)
        self.assertIn("ClassStrategy::InitCombatMultipliers(multipliers);", PRIEST_STRATEGY)

    def test_wand_requires_a_usable_wand(self):
        equip = body(TRIGGERS_CPP, "bool ai::HasWandEquipped(Player* bot)")
        self.assertIn("!ranged->IsBroken()", equip)
        run = body(TRIGGERS_CPP, "bool ai::IsWandAutoRepeatRunning(Player* bot)")
        self.assertIn("CURRENT_AUTOREPEAT_SPELL", run)
        self.assertIn("WAND_SHOOT_SPELL_ID", run)

    def test_healer_reserve_gate(self):
        gate = body(TRIGGERS_CPP, "bool ai::HealerWandAllowed(PlayerbotAI* ai, Unit* target)")
        self.assertIn("gate.noMana = WandLowMana(", gate)
        self.assertIn("sPlayerbotAIConfig.healerWandManaPct", gate)
        self.assertNotIn("< 5", gate)

    def test_wand_shoot_start_accepts_windup_gate(self):
        self.assertIn("bool WandShootStartAccepted(", WAND_POLICY)
        self.assertIn('#include "playerbot/WandPolicy.h"', AI_SPELLS)
        probe = body(AI_SPELLS, "bool PlayerbotAI::CheckCanCastSpell(uint32 spellid, Unit* target, uint8 effectMask, bool checkHasSpell, Item* itemTarget, bool ignoreRange, bool ignoreInCombat, bool ignoreMount, SpellCastResult* checkResult)")
        self.assertIn("WandShootStartAccepted(spellid, HasUsableWand(bot), spellInfo->IsAutoRepeatRangedSpell(),", probe)
        self.assertIn("result == SPELL_FAILED_DONT_REPORT", probe)
        cast = body(AI_SPELLS, "bool PlayerbotAI::CastSpell(uint32 spellId, Unit* target, Item* itemTarget, bool waitForSpell, uint32* outSpellDuration)")
        self.assertIn("bool const wandShootQueued =", cast)
        self.assertIn("WandShootStartAccepted(spellId, HasUsableWand(bot), pSpellInfo->IsAutoRepeatRangedSpell(),", cast)
        self.assertIn("CURRENT_AUTOREPEAT_SPELL", cast)
        self.assertIn("if (spellSuccess != SPELL_CAST_OK && !wandShootQueued)", cast)
        self.assertIn("if (!wandShootQueued)\n        NoteSpellGlobalCooldown(pSpellInfo);", cast)
        self.assertIn("ITEM_SUBCLASS_WEAPON_WAND", AI_SPELLS)
        self.assertIn("IsBroken()", AI_SPELLS)
        shoot_possible = body(SPELL_ACTIONS, "bool CastShootAction::isPossible()")
        shoot_execute = body(SPELL_ACTIONS, "bool CastShootAction::Execute(Event& event)")
        self.assertIn("!rangedWeapon->IsBroken()", shoot_possible)
        self.assertIn("!rangedWeapon->IsBroken()", shoot_execute)
        self.assertIn("target->IsAlive()", shoot_possible)

    def test_wand_detected_by_verified_spell_id(self):
        self.assertIn("WAND_SHOOT_SPELL_ID = 5019", WAND_POLICY)
        self.assertNotIn("WAND_SHOOT_CATEGORY", WAND_POLICY)
        stop = body(SPELL_ACTIONS, "bool StopWandAction::Execute(Event& event)")
        self.assertNotIn("getAttackTimer(RANGED_ATTACK)", stop)
        is_useful = body(SPELL_ACTIONS, "bool StopWandAction::isUseful()")
        self.assertIn("WAND_SHOOT_SPELL_ID", is_useful)
        is_wanding = body(TRIGGERS_CPP, "bool WandBlocksCastTrigger::IsWanding()")
        self.assertIn("WAND_SHOOT_SPELL_ID", is_wanding)
        healer_stop = body(PRIEST_TRIGGERS, "bool PriestHealerWandNotAllowedTrigger::IsActive()")
        self.assertIn("WAND_SHOOT_SPELL_ID", healer_stop)
        self.assertNotIn("WAND_SHOOT_CATEGORY", PRIEST_ACTIONS)


if __name__ == "__main__":
    unittest.main()
