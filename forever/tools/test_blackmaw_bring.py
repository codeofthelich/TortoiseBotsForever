"""Core adapter boundaries. The executable fixtures exercise policy and dispatch."""
from pathlib import Path
import unittest

RUN = Path(__file__).resolve().parents[1] / 'src/host/run'


class BlackmawBring(unittest.TestCase):
    def test_authority_before_dispatch(self):
        host = (RUN / 'TbRunTasks.cpp').read_text()
        bring, portal = host.split('static OrderAnswer BringToCave(', 1)[1].split('OrderAnswer UsePortal(', 1)
        dispatch = bring.index('BringPortalParty(')
        for check in ('!rec.commander.IsEmpty()', 'r.state != DungeonRun::State::Running', '!r.caveBringPending',
                      'r.portalRow != r.step', '!DungeonRun::CaveBringGate(r, gate)', 'map->GetId() != 2974',
                      'instance->GetOwningGroup() != lead->GetGroup()', 'script->GetBossState(5) != DONE',
                      'map->GetInstanceId() != rec.instanceId', '!RitualOwns(rec, bot, lead)',
                      '!rec.bound.count(bot->GetGUID())', 'GetHeightCompat(map,', 'h3::PreflightOrder('):
            with self.subTest(check=check):
                self.assertIn(check, bring[:dispatch])
        self.assertIn('WorldLocation const landing(2974, 3508.0f, 3030.0f, -60.687f', bring)
        call = portal.index('return BringToCave(')
        for guard in ('rec.leader != lead->GetGUID()', 'kPlanFlagLandingOnly', 'kPlanFlagPartyBring',
                      'gather || !rec.run.portalPlayers.empty()', 'bots.size() != lead->GetGroup()->GetMembersCount()'):
            self.assertIn(guard, portal[:call])
        self.assertLess(call, portal.index('FindNearestGameObject('))


if __name__ == '__main__':
    unittest.main()
