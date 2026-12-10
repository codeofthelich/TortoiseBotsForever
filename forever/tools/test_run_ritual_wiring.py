"""No-build source regression checks for the run ritual adapter.

These check integration and safety boundaries, not C++ execution or live behavior.
Executable pure-state/parser/facts fixtures live in test_run_tasks.cpp,
test_run_orders.cpp and test_run_facts_s9.cpp for the next authorized build.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
RUN = ROOT / 'forever/src/host/run'


def read(name):
    return (RUN / name).read_text()


def function(text, name):
    """Balanced body for these non-template production functions."""
    start = text.index('{', text.index(name))
    level = 1
    pos = start + 1
    while level:
        level += (text[pos] == '{') - (text[pos] == '}')
        pos += 1
    return text[start:pos]


class RitualWiring(unittest.TestCase):
    def test_live_refusal_has_a_parser_and_executor(self):
        parser = read('TbRunOrdersPure.h')
        self.assertIn('RemoteCommander::ParseRitualOrder(args, out.ritual)', parser)
        unsupported = parser[parser.index('for (char const* known :'):]
        self.assertNotIn('"ritual"', unsupported.split('code = "invalid"')[0])
        orders = read('TbRunOrders.cpp')
        case = orders.split('case od::Verb::Ritual:')[1].split('case od::Verb::Use:')[0]
        self.assertIn('ctx.runRec ? tasks::BeginRitual', case)
        self.assertIn('party.bots, p.ritual', case)

    def test_owned_plan_event_checked_before_reserving(self):
        body = function(read('TbRunTasks.cpp'), 'OrderAnswer BeginRitualTask(')
        reserve = body.index('RitualHolds().Reserve(')
        for guard in ('PlanStepKind::Ritual', 'kPlanFlagDoneData', 'kPlanFlagEncounter',
                      'order.spec.entry != step->entry', 'ritual::StartRefusal(RitualScript(lead)->GetData(hold->entry))',
                      'GetUniqueUseCount() != 0', 'ritual.casters != required',
                      'RitualOwns(rec, bot, lead)', 'RitualHolds().Claimed(', 'Busy(run.first,'):
            self.assertLess(body.index(guard), reserve, guard)

    def test_tick_checks_run_and_ownership_before_use(self):
        body = function(read('TbRunTasks.cpp'), 'void LookRitual(')
        use = body.index('SendGameObjectUse(bot, go)')
        for guard in ('rec->runId != task.runId', 'rec->run.step != task.step',
                      'DungeonRun::State::Running', 'GetInstanceId() != task.instance',
                      'RitualOwns(*rec, bot, lead)', 'ReservedBy(', 'LastCommandSeq(',
                      'GetGameObjectIfCanInteractWith(', 'ritual::Advance('):
            self.assertLess(body.index(guard), use, guard)
        self.assertLess(use, body.index('ritual::Used('))

    def test_event_state_read_through_the_tested_rules(self):
        # The encounter rules are the executable ones in TbRunRitualPure.h (test_run_tasks.cpp
        # TestRitualRetryFromFail): a FAIL the script keeps is at rest, so a retry is not refused `busy`.
        tasks = read('TbRunTasks.cpp')
        look = re.sub(r'//[^\n]*', '', function(tasks, 'void LookRitual('))
        self.assertIn('ritual::ObserveEvent(o, event, task.doneValue)', look)
        self.assertNotIn('o.eventReset =', look)
        self.assertNotIn('o.eventStarted =', look)
        begin = re.sub(r'//[^\n]*', '', function(tasks, 'OrderAnswer BeginRitualTask('))
        self.assertNotIn('!= NOT_STARTED', begin)
        self.assertIn('ritual::kEventFail == FAIL', tasks)

    def test_gather_timeout_names_the_members_not_at_the_altar(self):
        # uld-full-1200 step 121: the pause said only "ritual gathering timed out", so the run could not tell which
        # bot stayed away. LookRitual builds the reason with the tested helper (test_run_tasks.cpp
        # TestRitualGatherTimeoutText) and the policy's RitualStep parses the names for its one retry.
        body = re.sub(r'//[^\n]*', '', function(read('TbRunTasks.cpp'), 'void LookRitual('))
        self.assertIn('ritual::GatherTimeoutText(', body)

    def test_end_releases_the_gather_walk_outside_ownership(self):
        # PR #893 review: a ritual that ends badly (a fight first, a participant stunned, dead or moved) must still
        # release the gather walk's combat 'stay'. The decision is the tested rule ritual::EndRelease
        # (test_run_tasks.cpp TestRitualEndReleasesTheWalk); only the spell interrupt needs ownership.
        body = re.sub(r'//[^\n]*', '', function(read('TbRunTasks.cpp'), 'void EndRitual('))
        self.assertIn('ritual::EndRelease(rec && RitualOwns(*rec, bot, lead)', body)
        self.assertNotRegex(body, r'if \(rec && RitualOwns\(')
        release = body.index('if (bot && cleanup.releaseWalk)')
        self.assertLess(release, body.index('h3::ReleasePlaceStay(bot, m.walkSeq, m.walkX, m.walkY, m.walkZ, m.walkMap)'))
        self.assertLess(release, body.index('h3::ReleasePlacePassive(bot, m.walkSeq)'))
        self.assertLess(body.index('if (bot && cleanup.interruptCast)'), body.index('InterruptNonMeleeSpells('))

    def test_readiness_is_the_core_use_rule_without_line_of_sight(self):
        # The core's CMSG_GAME_OBJ_USE asks only GetGameObjectIfCanInteractWith, and a ritual's Use checks no
        # line of sight. A LOS test against the altar aims at its own origin, inside its collision model, so it
        # never passes: Uldaman's keepers and Archaedas altars timed out gathering with the party 1.3-3.5 yd away.
        body = function(read('TbRunTasks.cpp'), 'void LookRitual(')
        code = re.sub(r'//[^\n]*', '', body)
        ready = code[code.index('bool const inRange ='):]
        ready = ready[:ready.index(';')]
        self.assertIn('GetGameObjectIfCanInteractWith(task.target) == go', ready)
        self.assertNotIn('LOS', ready)
        self.assertNotIn('IsWithinLOSInMap(', code)

    def test_ritual_step_approaches_the_altar_before_its_order(self):
        # The task refuses `too-far` beyond AiPlayerbot.ReactDistance: the run's step must stand near the altar
        # (Facts::seen, kSeeYd) before it sends `ritual ...`, as a far hold does.
        policy = (ROOT / 'runtime/DungeonRunPolicy.h').read_text()
        body = function(policy, 'inline void RitualStep(')
        approach = body.index('ApproachHop(r, f, s, dt, order, "ritual altar")')
        self.assertIn('!f.seen', body[:approach])
        self.assertLess(approach, body.index('order = "ritual "'))

    def test_event_is_the_success_proof(self):
        pure = function(read('TbRunRitualPure.h'), 'inline Decision Advance(')
        self.assertRegex(pure, r'if \(o\.eventStarted\)\s+return s\.used == required')
        self.assertIn('Action::Done', pure)
        self.assertEqual(pure.count('Action::Done'), 1)
        host = function(read('TbRunTasks.cpp'), 'void LookRitual(')
        self.assertIn('script->GetData(task.eventId)', host)
        self.assertIn('ritual::ObserveEvent(o, event, task.doneValue)', host)
        observe = function(read('TbRunRitualPure.h'), 'inline void ObserveEvent(')
        self.assertIn('o.eventStarted = data == kEventInProgress || data == doneValue', observe)
        self.assertNotRegex(host, r'->(?:SetData|SetGoState|AddUniqueUse)\(')

    def test_pause_and_finished_task_release_only_own_reservations(self):
        host = read('TbRunTasks.cpp')
        cancel = function(host, 'void Cancel(ObjectGuid leader)')
        self.assertIn('EndRitual(leader,', cancel)
        finish = function(host, 'void EndRitual(')
        self.assertIn('ReservedBy(key, task.token)', finish)
        self.assertIn('ReleaseReserved(key, task.token)', finish)
        self.assertNotIn('RitualHolds().Release(', finish)
        self.assertIn('LastCommandSeq(m.guid) == m.commandSeq', finish)
        self.assertIn('LookRitual(it->first, rt, dt, nowMs)', host)
        self.assertIn('rt.byBot.empty() && !rt.ritual.active', host)

    def test_facts_bridge_cannot_fall_through_to_unknown_kind(self):
        text = read('TbRunFactsPure.h')
        case = text.split('case ai::PlanStepKind::Ritual:')[1].split('case ai::PlanStepKind::Gossip:')[0]
        for requirement in ('f.carrier = lead.name', 'if (run.orderSent)',
                            'f.taskReply = view.reply', 'f.carrierBusy = !view.busyKeys.empty()',
                            'DungeonRun::EventHoldAhead(run)', 'w.InstanceData(hold->entry, value)'):
            self.assertIn(requirement, case)

    def test_player_autofill_respects_gather_reservations(self):
        fill = (ROOT / 'forever/src/host/TbHostRitualFill.cpp').read_text()
        self.assertIn('RitualHolds().Claimed(', function(fill, 'bool HeldByCommander('))
        holds = (ROOT / 'runtime/RemoteCommanderTasks.h').read_text()
        self.assertIn('if (ReservedBy(bot, token)) Release(bot);', holds)
        self.assertIn('if (!token || Claimed(bot)) return false;', holds)

    def test_ritual_cannot_overlap_or_fabricate_item_results(self):
        tasks = read('TbRunTasks.cpp')
        other = function(tasks, 'OrderAnswer BeginTask(')
        self.assertIn('rt.ritual.active ||', other)
        begin = function(tasks, 'OrderAnswer BeginRitualTask(')
        self.assertIn('rt.ritual.active || !rt.byBot.empty()', begin)
        self.assertNotRegex(begin, r'(?:CastItemSpell|AddItem|StoreNewItem)\(')


if __name__ == '__main__':
    unittest.main()
