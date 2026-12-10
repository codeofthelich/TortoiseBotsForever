"""The line-of-sight pull's glue (#957, AiPlayerbot.DungeonRunLosPull): the key's default and its copy into the run's facts, the
glue's search that answers the policy's request once, and the search's rules (no liquid, a complete navmesh path, a sight ray per
shooter, only units out of combat count as another pack). The pure rules are in tools/test_dungeon_run_policy.cpp."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
CONFIG = (ROOT / "ai/playerbot/PlayerbotAIConfig.cpp").read_text()
CONF_DIST = (ROOT / "forever/conf/aiplayerbot.conf.dist").read_text()
FACTS = (ROOT / "forever/src/host/run/TbRunFacts.cpp").read_text()
FACTS_PURE = (ROOT / "forever/src/host/run/TbRunFactsPure.h").read_text()
RUN = (ROOT / "forever/src/host/run/TbRun.cpp").read_text()
STANDS = (ROOT / "forever/src/host/run/TbRunStands.cpp").read_text()
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
POLICY = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
RUN_ORDERS = (ROOT / "forever/src/host/run/TbRunOrders.cpp").read_text()


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class LosPullWiringTest(unittest.TestCase):
    def test_key_is_off_by_default_everywhere(self):
        self.assertIn('dungeonRunLosPull = config.GetBoolDefault("AiPlayerbot.DungeonRunLosPull", false);', CONFIG)
        self.assertRegex(CONF_DIST, r"(?m)^AiPlayerbot\.DungeonRunLosPull = 0$")
        self.assertIn("bool losPull = false;", FACTS_PURE)

    def test_key_reaches_the_facts_every_tick(self):
        self.assertIn("c.losPull = sPlayerbotAIConfig.dungeonRunLosPull;", FACTS)
        self.assertIn("f.losPull = c.losPull;", FACTS_PURE)

    def test_the_search_answers_the_policys_request_once(self):
        i = RUN.index("if (run.losPullWanted)")
        block = RUN[i:RUN.index("(void)DungeonRun::SpeedRateNow", i)]
        self.assertIn("SearchLosPoint(rec, run, facts.team, &cost);", block)
        # the search is the only caller of the policy's answer, so a request is answered in the tick it is made
        self.assertEqual(STANDS.count("LosPullPicked(run, candidates, idle, team);"), 2)

    def test_the_search_rules(self):
        fn = body(STANDS, "void SearchLosPoint(")
        self.assertIn("InLiquid(map, px, py, ground)", fn)               # no stand in liquid
        self.assertIn("c.wet = true;", fn)
        self.assertIn("IsInLineOfSightCompat(map, px, py, ground + 2.0f, shooter.x, shooter.y, shooter.z + 2.0f, true)", fn)
        path = body(STANDS, "static void ReadLosPath(")
        self.assertIn("(type & PATHFIND_NORMAL)", path)                  # a complete navmesh path that ends on the point
        self.assertIn("PATHFIND_INCOMPLETE", path)
        self.assertIn("<= kArriveYd", path)
        self.assertNotIn("DetourPointReachable(", path)                  # no partial path that stops short of the cover
        self.assertIn("PathInLiquid(map, way)", path)                    # ... that stays dry
        idle = body(STANDS, "static void ReadLosIdleHostiles(")
        self.assertIn("unit->IsInCombat()", idle)                        # another pack: out of combat (the pulled one is in it)
        self.assertIn("kLosPullIdleReadYd", idle)                        # one read wide enough for every follower way
        self.assertIn("LosIdleCounts(", idle)                             # ... filtered per unit
        # no sight read for a wet point, a path only for a point that no shooter sees
        self.assertLess(fn.index("c.wet = true;"), fn.index("IsInLineOfSightCompat("))
        self.assertLess(fn.index("IsInLineOfSightCompat("), fn.index("ReadLosPath(lead, map, c, &cost.pathQueries);"))

    def test_the_move_hold_is_kept_in_the_fight_and_dropped_after_it(self):
        lift = body(ORDERS, "void LiftRunHoldInFight(Player* bot, PlayerbotAI* ai)")
        # the sight pull's hold is skipped before any lift decision, and only the lead bot's
        self.assertIn("DungeonRun::LosPullKeepsHold(runRec->run)", lift)
        self.assertIn("runRec->leader == bot->GetGUID()", lift)
        # ... but only once the lift is due (a fight with a mob on a party member): not on every tick of a held bot
        self.assertGreater(lift.index("LosPullKeepsHold"), lift.index("run::RunHoldLifted("))
        self.assertEqual(lift.count("RunOf(bot)"), 1)
        resume = body(ORDERS, "void ResumeLiftedRunHold(Player* bot, PlayerbotAI* ai)")
        drop = resume.index("DungeonRun::LosPullHoldIs(runRec->run, hold.step, hold.losSerial)")
        self.assertLess(drop, resume.index("h3::QueueOrder("))      # dropped before it can be queued again
        self.assertLess(drop, resume.index("RunHoldFate("))

    def test_the_move_is_checked_again_as_it_goes_out(self):
        i = RUN.index("!LosPointStillClear(rec, run, facts.team)")
        self.assertIn("if (!order.empty() && !losVetoed)", RUN[i:i + 700])
        self.assertLess(i, RUN.index("OrderAnswer const answer = Issue(rec, order, nowMs, DungeonRun::IsGatherOrder(run, order),"))
        self.assertIn("order == run.losOrder", RUN[i - 200:i])
        fn = body(STANDS, "bool LosPointStillClear(")
        # the search's own rules: the point read again, judged by the policy's reject kinds (path length, beside the way, uncleared pack, idle pack)
        self.assertIn("ReadLosPath(lead, map, c, nullptr)", fn)
        self.assertIn("ReadLosFollowers(lead, followers)", fn)
        self.assertIn("ReadLosIdleHostiles(lead, run, followers, idle)", fn)
        self.assertIn("LosRouteClear(run, c, ways, idle, team)", fn)             # the lead bot's way and every follower's
        self.assertIn("ReadLosFollowerWays(followers, map, c, ways, nullptr)", fn)
        search = body(STANDS, "void SearchLosPoint(")
        self.assertLess(search.index("ReadLosFollowers(lead, followers);"), search.index("ReadLosIdleHostiles(lead, run, followers, idle);"))
        self.assertIn("ReadLosPath(lead, map, c, &cost.pathQueries)", search)
        # a point the lead bot's way passes is read for the followers' own ways too, and their verdict rejects it
        self.assertIn("ReadLosFollowerWays(followers, map, c, ways, &cost.pathQueries)", search)
        self.assertIn("c.followerBad = !LosRouteClear(run, c, ways, idle, team);", search)
        followers = body(STANDS, "static void ReadLosFollowers(")
        self.assertIn("GetMemberSlots()", followers)
        self.assertIn("kLosPullMaxPathYd", followers)                     # a straggler far off is no part of it
        path = body(STANDS, "static void ReadLosPath(")
        self.assertIn("(type & PATHFIND_NORMAL)", path)                   # a complete path that ends on the point
        self.assertIn("PathInLiquid(", path)
        idle = body(STANDS, "static void ReadLosIdleHostiles(")
        self.assertIn("unit->IsInCombat()", idle)
        self.assertIn("LosIdleCounts(", idle)                             # the followers' ways there too

    def test_the_hold_starts_only_when_the_whole_party_is_out_of_sight(self):
        run = RUN
        self.assertIn("LosSightExposed(rec, run, facts.engagedUnits)", run)
        self.assertIn("DungeonRun::LosSightAnswered(run, exposed)", run)
        fn = body(STANDS, "std::vector<std::string> LosSightExposed(")
        self.assertIn("IsInLineOfSightCompat(", fn)
        self.assertIn("GetMemberSlots()", fn)                              # every bot of the party, not the lead bot alone
        self.assertIn("check(lead);", fn)
        self.assertIn("bot->GetPet()", fn)                                 # a pet follows its bot into the cover too
        self.assertIn("exposed.push_back(bot->GetName() + \"'s pet\");", fn)

    def test_a_sight_pull_hold_no_fight_lifted_is_released_when_the_pull_ends(self):
        resume = body(ORDERS, "void ResumeLiftedRunHold(Player* bot, PlayerbotAI* ai)")
        i = resume.index("if (!found->second.lifted)")
        part = resume[i:resume.index("LiftedRunHold hold = found->second;")]
        self.assertIn("DungeonRun::LosPullHoldIs(losRun->run, found->second.step, found->second.losSerial)", part)   # that run's move number, on that step
        self.assertIn("losRun->runId == found->second.runId", part)
        self.assertIn("!DungeonRun::LosPullKeepsHold(losRun->run)", part)                     # only once the pull is over
        self.assertIn("RunHolds().erase(found);", part)
        self.assertIn("ai->LiftRunHold(true);", part)
        self.assertLess(resume.index("bot->IsInCombat()"), i)                                 # out of combat only

    def test_the_search_log_names_why_no_point_was_found(self):
        run = (ROOT / "forever/src/host/run/TbRun.cpp").read_text()
        self.assertIn("run.losRejects.c_str()", run)
        self.assertIn('found ? "" : "; rejected: "', run)

    def test_the_search_stops_at_the_first_ring_with_a_point(self):
        fn = body(STANDS, "void SearchLosPoint(")
        ring = fn.index("for (float ring = 3.0f")
        pick = fn.index("PickLosPoint(run, candidates, idle, team) >= 0", ring)
        self.assertLess(pick, fn.index("for (int i = 0; i < 16; ++i)", ring))
        self.assertIn("break;", fn[pick:pick + 120])

    def test_the_engaged_read_carries_the_pet_victim_and_the_stun_or_root(self):
        facts = (ROOT / "forever/src/host/run/TbRunFacts.cpp").read_text()
        self.assertIn("e.victimPet = e.hitsParty && !victim->IsPlayer();", facts)
        self.assertIn("e.immobile = RootedCompat(other) || other->HasUnitState(UNIT_STATE_STUNNED);", facts)
        self.assertIn("u.victimPet = e.victimPet;", FACTS_PURE)
        self.assertIn("e.victimBot = victim->GetName();", facts)
        self.assertIn("u.victimBot = e.victimBot;", FACTS_PURE)
        self.assertIn("u.immobile = e.immobile;", FACTS_PURE)
        self.assertIn("e.reachesTarget = fx::UnitReachesTarget(inMeleeReach, castsAtParty,", facts)
        self.assertIn("CURRENT_AUTOREPEAT_SPELL", facts)
        self.assertIn("u.reachesTarget = e.reachesTarget;", FACTS_PURE)

    def test_the_search_reads_packs_beside_the_followers_ways_too(self):
        fn = body(STANDS, "static void ReadLosIdleHostiles(")
        self.assertIn("std::vector<Player*> const& followers", fn)
        self.assertIn("kLosPullIdleReadYd", fn)
        self.assertIn("LosIdleCounts(", fn)
        # no extra grid visit per follower: one read, filtered per unit
        self.assertEqual(fn.count("HostileCreaturesAround("), 1)
        for caller in (body(STANDS, "void SearchLosPoint("), body(STANDS, "bool LosPointStillClear(")):
            self.assertLess(caller.index("ReadLosFollowers(lead, followers);"),
                            caller.index("ReadLosIdleHostiles(lead, run, followers, idle);"))
        idle = body(POLICY, "inline bool LosIdleCounts(")
        self.assertIn("kLosPullMaxYd + kLosPullReachSlackYd + kLosPullIdleYd", idle)   # the point's own reach, outer ring included
        self.assertIn("kLosPullMaxPathYd + kLosPullPathIdleYd", idle)     # the lead and every follower
        self.assertIn("for (const PathPoint& f : followers)", idle)

    def test_the_hold_ends_when_a_shooter_sees_a_bot_again(self):
        self.assertIn("r.losSightKnown && !r.losExposed.empty()", POLICY)
        self.assertIn("a shooter sees \" + r.losExposed + \" again, fighting", POLICY)
        self.assertIn("if (r.losPhase != LosPullPhase::Go && r.losPhase != LosPullPhase::Hold)", POLICY)  # the answer is recorded in the hold too

    def test_the_hold_carries_the_sight_pulls_own_move_number(self):
        self.assertIn("++r.losMoveSerial;", POLICY)
        self.assertIn("serial == r.losMoveSerial", POLICY)
        self.assertNotIn("LosPullMoveIs", ORDERS)
        self.assertIn("hold.losSerial = o.losSerial;", body(ORDERS, "void RememberRunHold(Player* bot, Order const& o)"))
        self.assertIn("run.losMoveSerial", RUN)                           # the glue passes it to the order
        orders_h = (ROOT / "forever/src/host/run/TbRunOrders.h").read_text()
        self.assertIn("uint32 losSerial = 0", orders_h)
        api = (ROOT / "forever/src/host/TbOrdersApi.h").read_text()
        self.assertIn("uint32 losSerial = 0", api)
    def test_the_pull_end_releases_the_tank_hold_in_a_fight(self):
        i = RUN.index("run.losMoveSet && !DungeonRun::LosPullKeepsHold(run)")
        self.assertIn("h3::ReleaseLosPullHold(rec.leader)", RUN[i:i + 120])   # every ending, not only the ones with an event
        rel = body(ORDERS, "void ReleaseLosPullHold(ObjectGuid leader)")
        self.assertIn("DungeonRun::LosPullHoldIs(runRec->run, found->second.step, found->second.losSerial)", rel)
        self.assertIn("DungeonRun::LosPullKeepsHold(runRec->run) ||", rel)  # only once the pull is over
        self.assertIn("ai->LiftRunHold(", rel)
        self.assertIn("bot->IsInCombat()", rel)                           # in a fight, not only out of it
        # In a fight the record stays, so the out-of-combat resume still puts the bot's own movement back.
        self.assertLess(rel.index("if (!inCombat)"), rel.rindex("RunHolds().erase(found);"))
        # ... and a newer order that owns the bot (a player's own stay) is never stripped: the stale record goes without a lift.
        self.assertLess(rel.index("if (!ai->RunHoldActive())"), rel.index("ai->LiftRunHold("))
        self.assertIn("if (!found->second.lifted)\n            RunHolds().erase(found);", rel)
        # The in-fight release marks the record lifted, so the out-of-combat resume restores the movement instead of a later tick erasing it.
        self.assertLess(rel.index("found->second.lifted = true;"), rel.index("ai->LiftRunHold("))
        self.assertIn("void ReleaseLosPullHold(ObjectGuid leader);", (ROOT / "forever/src/host/TbOrdersApi.h").read_text())

    def test_a_sight_move_that_outlived_its_pull_is_dropped(self):
        live = body(ORDERS, "bool LosPullMoveLive(Player* bot, Order const& o)")
        self.assertIn("DungeonRun::LosPullPhase::Go", live)                # the move's own phase ...
        self.assertIn("DungeonRun::LosPullPhase::Hold", live)              # ... or the hold it leads to (the queued move may still place its stay)
        self.assertIn("DungeonRun::LosPullHoldIs(rec->run, rec->run.step, o.losSerial)", live)
        run = body(ORDERS, "std::string Run(Player* bot, PlayerbotAI* ai, Order const& o)")
        i = run.index("if (o.losSerial != 0 && !LosPullMoveLive(bot, o))")
        self.assertIn('return "ok";', run[i:i + 500])                      # never a late refusal the run would pause over
        self.assertLess(i, run.index("bool const holdOrder ="))            # before any state change
        # The queue asks the same before its own side effects: a discarded move cancels no pending interrupt.
        self.assertIn("bool const staleSightMove = order.losSerial != 0 && !LosPullMoveLive(bot, order);", ORDERS)
        self.assertIn("uint32 const droppedInterrupt = staleSightMove || staleHoldWalk ? 0", ORDERS)
        # ... before its expiry and errand clears too: a discard is never a failure the run would pause over.
        self.assertIn("bool const expired = !staleSightMove && !staleHoldWalk && now - order.queuedAt > OrderMaxAgeMs;", ORDERS)
        self.assertIn('std::string result = staleSightMove ? "ok" : staleHoldWalk ? "fail:cancelled" : expired ? "fail:expired" '
                      ': Run(bot, ai, order);', ORDERS)
        # Every order of the sight move carries it: the tank's come and each follower's follow.
        self.assertEqual(RUN_ORDERS.count("batch.Back().losSerial = ctx.losSerial;"), 2)
    def test_a_late_settlement_of_the_sight_move_is_no_pause(self):
        self.assertIn("losMoveOrder", POLICY)
        refused = body(POLICY, "inline void OrderRefused(Run& r, const std::string& order, const std::string& answer, const Facts* facts = nullptr)")
        i = refused.index("if (!r.losMoveOrder.empty() && order == r.losMoveOrder)")
        self.assertIn("return;", refused[i:i + 250])
        go = refused.index("r.losPhase == LosPullPhase::Go && !r.losOrder.empty()")
        self.assertLess(go, i)                                # after the live pull's own handler

    def test_a_finished_run_ends_the_pull_and_releases_the_hold(self):
        finish = body(RUN, "uint32 Finish(RunRec& rec, uint32 nowMs, bool stopped, std::string const& why, bool deferRelease = false)")
        self.assertIn("DungeonRun::EndLosPull(rec.run);", finish)
        self.assertIn("h3::ReleaseLosPullHold(rec.leader);", finish)

    def test_a_paused_run_ends_the_pull_and_lets_the_hold_go(self):
        i = RUN.index("---- paused: only the pauses that end by themselves")
        part = RUN[i:i + 1200]
        self.assertIn("DungeonRun::EndLosPull(run);", part)
        self.assertIn("h3::ReleaseLosPullHold(rec.leader);", part)

    def test_a_straggler_follower_is_not_dragged_to_the_cover(self):
        move = body(RUN_ORDERS, "OrderAnswer DoMove(Party const& ctx, ResolvedParty const& party, od::Parsed const& p, std::string const& order, uint32 nowMs, bool gather)")
        self.assertIn("if (ctx.losSerial != 0 && ai::PlanDistance(", move)
        i = move.index("if (ctx.losSerial != 0 && ai::PlanDistance(")
        self.assertIn("> DungeonRun::kLosPullMaxPathYd)", move[i:i + 400])
        self.assertLess(i, move.index('batch.Add(bot, "follow", false, false);'))

    def test_the_idle_read_covers_the_outer_ring(self):
        self.assertIn("kLosPullMaxYd + kLosPullReachSlackYd)", POLICY)      # the point acceptance
        self.assertIn("kLosPullMaxYd + kLosPullReachSlackYd + kLosPullIdleYd", POLICY)   # the read's own reach
        idle = body(STANDS, "static void ReadLosIdleHostiles(")
        self.assertIn("kLosPullMaxYd + kLosPullReachSlackYd + kLosPullIdleYd", idle)

if __name__ == "__main__":
    unittest.main()
