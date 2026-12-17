"""Wiring pins for automatic crowd control by default and the widened loose-add rule.

The rules are pure in ai/playerbot/policy/combat/AutoCcPolicy.h and tools/test_auto_cc_policy.cpp
exercises them standalone. These pins prove the live code reaches them:

  * SliceAiFactory gives "auto cc" to a bot owned by a real player in a party, but not in raids,
    battlegrounds or a guided dungeon run;
  * CcTargetValue fills the policy's facts from the live group (any group member or a member's pet
    except a tank) and leaves a healer's pick to another non-healer party bot when it fits;
  * the auto branch keeps the nearest fitting target and skips spells not allowed for automatic CC;
  * TbTactics leaves the kit default alone until the player sets the toggle, and saves an explicit
    auto cc toggle through PlayerbotDbStore;
  * the addon action still routes auto cc through tactics::ApplyToggle, and the docs describe the
    new default.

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
TACTICS = ROOT / "forever/src/host/TbTactics.cpp"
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
        self.assertIn('#include "playerbot/policy/combat/AutoCcPolicy.h"', factory)
        body = factory[factory.index("void AiFactory::AddDefaultCombatStrategies("):]
        body = body[:body.index("void AiFactory::AddDefaultNonCombatStrategies(", body.index("void AiFactory::AddDefaultCombatStrategies("))]
        self.assertIn("ai::autocc::AutoCcDefaultEnabled(", body)
        self.assertIn("facade->HasRealPlayerMaster()", body)
        self.assertIn("group != nullptr", body)
        self.assertIn("group->isRaidGroup()", body)
        self.assertIn("player->GetMap()->IsRaid()", body)
        self.assertIn("IsInRunningDungeonRun(player)", body)
        self.assertIn("player->InBattleground()", body)
        self.assertIn('combatEngine->addStrategy("auto cc")', body)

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

    def test_dungeon_gate_still_reads_the_auto_cc_strategy(self):
        source = TRIGGERS.read_text()
        self.assertIn('if (!ai->HasStrategy("auto cc", BotState::BOT_STATE_COMBAT) &&', source)
        self.assertIn("bot->GetMap()->IsDungeon() && !bot->GetMap()->IsRaid()", source)

    def test_tactics_keeps_the_kit_default_until_the_player_sets_it(self):
        source = TACTICS.read_text()
        self.assertIn("bool autoccSet = false;", source)
        before = source[source.index("void BeforeTick(Player* bot"):]
        before = before[:before.index("\nbool Preflight", before.index("void BeforeTick(Player* bot"))]
        self.assertIn("if (t.autoccSet)", before)
        self.assertIn('ai->HasStrategy("auto cc", BotState::BOT_STATE_COMBAT) != t.autocc', before)
        self.assertIn("t.autoccSet = true;", source)
        self.assertIn("sPlayerbotDbStore.Save(ai);", source)
        self.assertIn("playerbot/PlayerbotDbStore.h", source)

    def test_addon_and_docs_name_the_default_and_persistence(self):
        addon = ADDON_ACTIONS.read_text()
        self.assertIn('tactics::ApplyToggle(bot, verb, op, state, code, detail)', addon)
        party = PARTY_DOC.read_text()
        self.assertNotIn("auto-CC toggle (off by default)", party)
        self.assertIn("on by default for a bot owned by a real player in a party", party)
        self.assertIn("saved with the bot's strategies", party)
        self.assertIn("auto cc", party)
        self.assertIn("Auto CC", ADDON_DOC.read_text())
        self.assertIn("saved with the bot's strategies", ADDON_DOC.read_text())


if __name__ == "__main__":
    unittest.main()
