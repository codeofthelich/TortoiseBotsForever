"""Wiring pins for automatic crowd control by default and the widened loose-add rule.

The rules are pure in ai/playerbot/policy/combat/AutoCcPolicy.h and tools/test_auto_cc_policy.cpp
exercises them standalone. These pins prove the live code reaches them:

  * SliceAiFactory gives "auto cc" to a bot owned by a real player in a party, but not in raids,
    battlegrounds or a guided dungeon run; the shared file also applies the default after a
    saved strategy snapshot is replayed and when the bot's master or group changes;
  * the "auto cc off" marker strategy is registered in both strategy contexts;
  * CcTargetValue fills the policy's facts from the live group (any group member or a member's pet
    except a tank), blocks only a tank-attacking/targeting or already-hurt add, and leaves a
    healer's pick to another non-healer party bot whose spell is really automatic for that creature;
  * the auto branch keeps the nearest fitting target and skips spells not allowed for automatic CC;
  * the DPS target pick, tank assist and defend paths leave a unit under breakable CC and fall back
    to its next target, and the current target/DoT rules stop attacking it;
  * TbTactics writes the explicit marker pair and saves it through PlayerbotDbStore, with no
    in-memory autoccSet left; strategy edits normalize to the same pair;
  * the addon action still routes auto cc through tactics::ApplyToggle, and the docs describe the
    new default and remembered explicit off.

Run: python3 -m unittest forever/tools/test_1276_auto_cc_wiring.py
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
POLICY = ROOT / "ai/playerbot/policy/combat/AutoCcPolicy.h"
CC_TARGET = ROOT / "ai/playerbot/strategy/values/CcTargetValue.cpp"
FACTORY = ROOT / "forever/src/slice/SliceAiFactory.cpp"
STORE = ROOT / "forever/src/slice/SliceDbStore.cpp"
STRATEGY_MARKER = ROOT / "ai/playerbot/strategy/generic/AutoCcStrategy.h"
STRATEGY_CONTEXT = ROOT / "ai/playerbot/strategy/StrategyContext.h"
SLICE_CONTEXT = ROOT / "forever/src/slice/SliceAiObjectContext.cpp"
TACTICS = ROOT / "forever/src/host/TbTactics.cpp"
AI_CPP = ROOT / "ai/playerbot/PlayerbotAI.cpp"
ENGINE_BRAIN = ROOT / "forever/src/host/TbEngineBrain.cpp"
ADDON_ACTIONS = ROOT / "forever/src/host/TbAddonActions.cpp"
TRIGGERS = ROOT / "ai/playerbot/strategy/triggers/GenericTriggers.cpp"
PARTY_DOC = ROOT / "docs/play/commands/party-actions.md"
ADDON_DOC = ROOT / "docs/play/commands/addon.md"


class AutoCcWiring(unittest.TestCase):
    def test_pure_policy_test_passes(self):
        if shutil.which("g++") is None:
            raise unittest.SkipTest("no g++")
        build = pathlib.Path(tempfile.mkdtemp(prefix="tbf1276-"))
        try:
            binary = build / "test_auto_cc_policy"
            built = subprocess.run(
                ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra",
                 str(ROOT / "tools/test_auto_cc_policy.cpp"), "-o", str(binary)],
                capture_output=True, text=True, timeout=120)
            self.assertEqual(0, built.returncode, built.stdout + built.stderr)
            ran = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120)
            self.assertEqual(0, ran.returncode, ran.stdout + ran.stderr)
            self.assertIn("RESULT: PASS", ran.stdout)
        finally:
            shutil.rmtree(build, ignore_errors=True)

    def test_factory_gives_auto_cc_by_default_only_to_a_real_players_party(self):
        factory = FACTORY.read_text()
        self.assertIn('#include "host/TbAutoCc.h"', factory)
        body = factory[factory.index("void AiFactory::AddDefaultCombatStrategies("):]
        body = body[:body.index("void AiFactory::AddDefaultNonCombatStrategies(", body.index("void AiFactory::AddDefaultCombatStrategies("))]
        self.assertIn("TortoiseBots::autocc::ApplyAutoCcDefault(player, facade)", body)
        self.assertIn("void ApplyAutoCcDefault(Player* player, PlayerbotAI* ai)", factory)
        self.assertIn("ai::autocc::AutoCcDefaultEnabled(", factory)
        self.assertIn("facade->HasRealPlayerMaster()", factory)
        self.assertIn("group != nullptr", factory)
        self.assertIn("group->isRaidGroup()", factory)
        self.assertIn("player->GetMap()->IsRaid()", factory)
        self.assertIn("IsInRunningDungeonRun(player)", factory)
        self.assertIn("player->InBattleground()", factory)
        self.assertIn('combatEngine->addStrategy("auto cc")', factory)
        self.assertIn('combatEngine->removeStrategy("auto cc")', factory)

    def test_snapshot_load_reapplies_the_auto_cc_default(self):
        store = STORE.read_text()
        self.assertIn('#include "host/TbAutoCc.h"', store)
        body = store[store.index("void LoadAll("):]
        body = body[:body.index("void SaveAll(")]
        self.assertIn("TortoiseBots::autocc::ApplyAutoCcDefault(ai->GetBot(), ai);", body)
        self.assertGreaterEqual(body.count("ApplyAutoCcDefault"), 2)
        replay = body.index("ai->GetAiObjectContext()->Load(values);")
        self.assertLess(replay, body.rindex("ApplyAutoCcDefault"), "LoadAll must apply the default after the replay")
        pool = body.index("PoolSkipsStrategies(ai)")
        self.assertIn("ApplyAutoCcDefault", body[pool:body.index("return;", pool)])
        engine = ENGINE_BRAIN.read_text()
        self.assertIn("TortoiseBots::autocc::ApplyAutoCcDefault(brain->bot, brain->ai);", engine)

    def test_auto_cc_off_marker_registered_in_both_contexts(self):
        marker = STRATEGY_MARKER.read_text()
        self.assertIn('getName() override { return "auto cc off"; }', marker)
        self.assertIn("class AutoCcOffStrategy", marker)
        strategy_ctx = STRATEGY_CONTEXT.read_text()
        self.assertIn('creators["auto cc off"] = [](PlayerbotAI* ai) { return new AutoCcOffStrategy(ai); };', strategy_ctx)
        slice_ctx = SLICE_CONTEXT.read_text()
        self.assertIn('creators["auto cc off"] = [](PlayerbotAI* ai) { return new AutoCcOffStrategy(ai); };', slice_ctx)

    def test_cc_target_uses_the_policy_and_widens_the_victim_set(self):
        source = CC_TARGET.read_text()
        self.assertIn('#include "playerbot/policy/combat/AutoCcPolicy.h"', source)
        self.assertIn("autocc::IsAutoCcTarget(facts)", source)
        self.assertIn("autocc::AutoCcCandidateFacts facts", source)
        self.assertIn("autocc::HealerDefersToOther(", source)
        self.assertIn("autocc::SpellAllowedForAutoCc(", source)
        self.assertIn("autocc::SpellFitsCreature(", source)
        self.assertIn("victimIsGroupMember = true", source)
        self.assertIn("victimIsGroupPet = true", source)
        self.assertIn("victimIsTank = PlayerbotAI::IsTank(", source)
        self.assertNotIn("PlayerbotAI::IsHeal(victimPlayer)", source)
        self.assertNotIn("ai->IsRanged(victimPlayer)", source)
        # One mob per bot and the nearest candidate.
        self.assertIn("botAlreadyCcing", source)
        self.assertIn("if (!result || distance < maxDistance)", source)

    def test_cc_target_blocks_only_tank_on_and_hurt_adds(self):
        source = CC_TARGET.read_text()
        policy = POLICY.read_text()
        self.assertIn("AutoCcTargetHealthThresholdPct", policy)
        self.assertNotIn("groupAttackingOrTargeting", policy)
        self.assertNotIn("groupAttackingOrTargeting", source)
        self.assertIn("facts.tankAttackingOrTargeting = IsTankAttackingOrTargeting(creature)", source)
        self.assertIn("facts.healthPct = creature->GetHealthPct()", source)
        self.assertIn("IsTankAttackingOrTargeting(Unit* creature)", source)
        self.assertIn("PlayerbotAI::IsTank(member)", source)
        self.assertIn("if (!assignedTarget && !autoCc && IsGroupFighting(creature))", source)

    def test_dps_leaves_breakable_cc_and_stops_its_dot(self):
        possible = (ROOT / "ai/playerbot/strategy/values/PossibleAttackTargetsValue.cpp").read_text()
        tval_h = (ROOT / "ai/playerbot/strategy/values/TargetValue.h").read_text()
        tval_cpp = (ROOT / "ai/playerbot/strategy/values/TargetValue.cpp").read_text()
        dps = (ROOT / "ai/playerbot/strategy/values/DpsTargetValue.cpp").read_text()
        tank = (ROOT / "ai/playerbot/strategy/values/TankTargetValue.cpp").read_text()
        invalid = (ROOT / "ai/playerbot/strategy/values/InvalidTargetValue.cpp").read_text()
        attack = (ROOT / "ai/playerbot/strategy/actions/AttackAction.cpp").read_text()
        choose = (ROOT / "ai/playerbot/strategy/actions/ChooseTargetActions.cpp").read_text()
        spells = (ROOT / "ai/playerbot/strategy/actions/GenericSpellActions.cpp").read_text()
        # Sleep, repentance and the rest of the breakable auras are in the
        # shared breakable-CC test, not only the AoE guard's list.
        self.assertIn('"hibernate"', possible)
        self.assertIn('"repentance"', possible)
        self.assertIn('"freezing trap effect"', possible)
        self.assertIn("IsCrowdControlledForDamage", tval_h)
        self.assertIn("SkipsCrowdControlledTarget", tval_h)
        self.assertIn("PossibleAttackTargetsValue::HasBreakableCC(unit, bot)", tval_cpp)
        self.assertIn("SkipsCrowdControlledTarget", tval_cpp)
        # Every DPS pick (caster/general/combo, find-max-hp, runner finish and
        # the tank's-target early pick) leaves a controlled unit.
        self.assertGreaterEqual(dps.count("FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, attacker)"), 4)
        self.assertIn("FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, unit)", dps)
        self.assertIn("FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, tankTarget)", dps)
        self.assertIn("SkipsCrowdControlledTarget(ai, attacker)", tank)
        # The current target stops attacking it (immediate invalid-target check
        # and the autonomous attack action stop the swing/cast).
        self.assertIn("FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, target)", invalid)
        self.assertIn("FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, target)", attack)
        self.assertIn("bot->AttackStop();", attack)
        self.assertIn("FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, target)", choose)
        # The DoT row honors the auto cc strategy too, not only the run key.
        self.assertIn('ai->HasStrategy("auto cc", BotState::BOT_STATE_COMBAT)', spells)
        self.assertIn("FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, target)", spells)

    def test_dungeon_gate_still_reads_the_auto_cc_strategy(self):
        source = TRIGGERS.read_text()
        self.assertIn('if (!ai->HasStrategy("auto cc", BotState::BOT_STATE_COMBAT) &&', source)
        self.assertIn("bot->GetMap()->IsDungeon() && !bot->GetMap()->IsRaid()", source)

    def test_tactics_writes_the_marker_and_keeps_the_snapshot(self):
        source = TACTICS.read_text()
        self.assertNotIn("autoccSet", source)
        self.assertNotIn("t.autocc", source)
        before = source[source.index("void BeforeTick(Player* bot"):]
        before = before[:before.index("\nbool Preflight", before.index("void BeforeTick(Player* bot"))]
        self.assertNotIn('ai->HasStrategy("auto cc", BotState::BOT_STATE_COMBAT) != t.autocc', before)
        self.assertNotIn("if (t.autoccSet)", before)
        self.assertIn('wanted ? "-auto cc off,+auto cc" : "-auto cc,+auto cc off"', source)
        self.assertIn("sPlayerbotDbStore.Save(ai);", source)
        self.assertIn("playerbot/PlayerbotDbStore.h", source)
        self.assertIn("NormalizeAutoCcStrategyEdit", POLICY.read_text())
        self.assertIn("NormalizeAutoCcStrategyEdit", AI_CPP.read_text())

    def test_addon_and_docs_name_the_default_and_persistence(self):
        addon = ADDON_ACTIONS.read_text()
        self.assertIn('tactics::ApplyToggle(bot, verb, op, state, code, detail)', addon)
        party = PARTY_DOC.read_text()
        self.assertNotIn("auto-CC toggle (off by default)", party)
        self.assertIn("on by default for a bot owned by a real player in a party", party)
        self.assertIn("saved with the bot's strategies", party)
        self.assertIn("explicit off is remembered", party)
        self.assertIn("auto cc", party)
        self.assertIn("Auto CC", ADDON_DOC.read_text())
        self.assertIn("saved with the bot's strategies", ADDON_DOC.read_text())


if __name__ == "__main__":
    unittest.main()
