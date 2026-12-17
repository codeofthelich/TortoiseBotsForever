#!/usr/bin/env python3
"""Wiring checks for #1288 (Deadmines Sneed: stand holds, pet attacks, instance death log, downrank damage rate).

The pure rules live in ai/playerbot/BossStandPolicy.h, ai/playerbot/policy/heal/HealDownrankPolicy.h and
runtime/policy/pet/PetAttackTargetPolicy.h; these pins prove the game code actually calls them.

Run: python3 -m unittest tools/test_1288_stand_pet_heal_wiring.py
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SLICE = (ROOT / "forever/src/slice/SliceBossTactics.cpp").read_text()
ATTACK = (ROOT / "ai/playerbot/strategy/actions/AttackAction.cpp").read_text()
ATTACK_H = (ROOT / "ai/playerbot/strategy/actions/AttackAction.h").read_text()
TRIGGERS = (ROOT / "ai/playerbot/strategy/triggers/GenericTriggers.cpp").read_text()
GENERIC_H = (ROOT / "ai/playerbot/strategy/actions/GenericActions.h").read_text()
GENERIC = (ROOT / "ai/playerbot/strategy/actions/GenericActions.cpp").read_text()
AI = (ROOT / "ai/playerbot/PlayerbotAI.cpp").read_text()
SPELL = (ROOT / "ai/playerbot/strategy/actions/GenericSpellActions.cpp").read_text()
STAND = (ROOT / "ai/playerbot/BossStandPolicy.h").read_text()
DOWNRANK = (ROOT / "ai/playerbot/policy/heal/HealDownrankPolicy.h").read_text()


def body(text, signature):
    start = text.index(signature)
    end = text.index("\n}\n", start)
    return text[start:end]


class StandPoints(unittest.TestCase):
    def test_the_read_seat_is_validated_against_the_boss_now_and_skipped_once(self):
        find = body(SLICE, "BossStandTarget FindBossStand(")
        self.assertIn("ValidateStandSeat(role,seat.x,seat.y,seat.z,", find)
        self.assertIn("IsInLineOfSightCompat(bot->GetMap(),seat.x,seat.y,", find)
        self.assertIn("GetRaidTankRoles(ai).MainTank()", find)
        self.assertIn("HealReachLimit(ai)", find)
        self.assertIn("StandSkipNote(memory.skip,seat.x,seat.y,skip)", find)
        self.assertIn('rule=stand-skip reason=%s', SLICE)
        self.assertIn("StandHoldBossGone(memory.hold,heldBossInFight,heldBossAlive)", find)
        self.assertIn("StandBossEntryAliveNearby(bot,memory.hold.bossEntry)", find)
        self.assertIn("memory.hold=StandHold();", find)
        self.assertIn("kBossStandRangedMinYd = 8.0f", STAND)
        self.assertIn("kBossStandRangedMaxYd = 35.0f", STAND)

    def test_arrival_uses_the_two_dimensional_seat_tolerance_so_the_hold_stops_walking(self):
        self.assertIn("!StandArrived(bot->GetPositionX(),bot->GetPositionY(),seat.x,seat.y)", SLICE)
        action = body(SLICE, "bool BossTacticsStandAction::Execute(")
        self.assertIn("StandArrived(bot->GetPositionX(),bot->GetPositionY(),seat.x,seat.y)", action)
        self.assertIn("StandArrived", STAND)


class PetAttack(unittest.TestCase):
    def test_pet_attack_trigger_and_action_use_the_resolved_target(self):
        self.assertIn("Unit* PetAttackTarget(PlayerbotAI* ai);", ATTACK_H)
        self.assertIn("Unit* ai::PetAttackTarget(PlayerbotAI* ai)", ATTACK)
        self.assertIn("PickPetAttackTarget(facts)", ATTACK)
        self.assertIn("master->GetVictim()", ATTACK)
        self.assertIn("tank->GetVictim()", ATTACK)
        trigger = body(TRIGGERS, "bool PetAttackTrigger::IsActive()")
        self.assertIn("Unit* target = PetAttackTarget(ai);", trigger)
        self.assertNotIn('AI_VALUE(Unit*, "current target")', trigger)
        self.assertIn("Unit* GetTarget() override;", GENERIC_H)
        self.assertIn("Unit* PetAttackAction::GetTarget()", GENERIC)
        self.assertIn("return PetAttackTarget(ai);", GENERIC)


class InstanceDeathLog(unittest.TestCase):
    def test_a_death_inside_an_instance_logs_killer_and_tank_health(self):
        death = body(AI, "void PlayerbotAI::OnDeath()")
        self.assertIn("deadMap->IsDungeon() || deadMap->IsRaid()", death)
        self.assertIn('"[W1] death bot=%s level=%u map=%u killer=%s killer_entry=%u tank_hp=', death)
        self.assertLess(death.index("[W1] death bot=%s"), death.index("ClearLastKiller();"))
        self.assertIn("tank->GetHealthPct()", death)
        self.assertIn("lastKiller_.entry", death)


class DownrankDamageRate(unittest.TestCase):
    def test_the_rank_need_includes_damage_expected_during_the_cast(self):
        downrank = body(SPELL, "uint32 HealPartyMemberAction::DownrankSpellId(")
        self.assertIn("topInfo->CalcCastTime()", downrank)
        self.assertIn("expectedDamageDuringCast", downrank)
        self.assertIn('AI_VALUE2(uint32, "incoming damage", GetTargetName())', downrank)
        self.assertIn("state.expectedDamageDuringCast", DOWNRANK)


if __name__ == "__main__":
    unittest.main()
