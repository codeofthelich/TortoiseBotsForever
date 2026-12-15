"""The run engine's rework of issue #313, pinned where the glue lives (the policy halves are in tools/test_dungeon_run_policy.cpp,
tools/test_abandoned_instance_policy.cpp and forever/tools/test_run_tank_role.cpp: a host file with a Player cannot be a standalone
test, so the calls that carry the behaviour are pinned here).

Real story (observer run 2026-11-25, runA1): one pull at leg 8 step 76; the healer on `follow` walked in behind the tank (11.6 -> 5.2 yd),
was killed at the pack, revived at the entrance, and died five more times walking back ALONE on the navmesh's shortest path through packs
the party never cleared. The tank's pause `lead-off-map` was correct; the tank left the instance alive and died on map 1.

(a) A member revived away from the party walks to the lead bot's own spot, never a plan point and never a `follow`; a member that
    makes no way there is brought to it by the run's own teleport (`bring`, bots only). A summon walk refused beyond
    AiPlayerbot.ReactDistance falls back to the party's cleared points, one `walk` per point, to the lead bot's own point.
(b) The run's own `pull` / `pullback` keeps each healer where it stands, under the pull window's own release, and lets it go when the tank
    leaves the pull healer's reach or its sight.
(c) A live run's member holds the Dungeon lease the abandoned-instance sweep exempts, and a member seen alive off the plan's map writes an
    `off-map` event (the datum the next live run needs).
(d) A dead lead bot is off the map only away from the plan's map.
(e) The named tank's role at the run start is the maintainer's own work on dev (TbRun.cpp PrepareRunTank / RestoreRunTank): this change does not touch it.
"""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ORDERS = (ROOT / "forever/src/host/TbOrders.cpp").read_text()
ORDERS_API = (ROOT / "forever/src/host/TbOrdersApi.h").read_text()
ORDERS_PURE = (ROOT / "forever/src/host/run/TbRunOrdersPure.h").read_text()
RUN = (ROOT / "forever/src/host/run/TbRun.cpp").read_text()
RUN_HEADER = (ROOT / "forever/src/host/run/TbRun.h").read_text()
RUN_ORDERS = (ROOT / "forever/src/host/run/TbRunOrders.cpp").read_text()
POLICY = (ROOT / "runtime/DungeonRunPolicy.h").read_text()
FACTS = (ROOT / "forever/src/host/run/TbRunFacts.cpp").read_text()
FACTS_PURE = (ROOT / "forever/src/host/run/TbRunFactsPure.h").read_text()
PLAYER_LED = (ROOT / "runtime/PlayerLedPolicy.h").read_text()
COMMANDS_FILE = ROOT / "commands/Commander.cpp"
OWNERSHIP = (ROOT / "forever/src/host/TbHostOwnership.cpp").read_text()
CONFIG = (ROOT / "ai/playerbot/PlayerbotAIConfig.cpp").read_text()
PULL_ACTIONS = (ROOT / "ai/playerbot/strategy/actions/PullActions.cpp").read_text()
PULL_HEADER = (ROOT / "ai/playerbot/strategy/actions/PullActions.h").read_text()


def body(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


class Run313WiringTest(unittest.TestCase):
    def test_run_pulls_hold_their_healers_where_they_stand(self):
        # Both run pull branches (the plain `pull` and `pullback`) hand the party to the hold.
        self.assertEqual(ORDERS.count("HoldRunPullHealers(bot);"), 2)
        hold = body(ORDERS, "void HoldRunPullHealers(Player* tank)", "\n}\n")
        self.assertIn("sPlayerbotAIConfig.dungeonRunPullHoldHealer", hold)
        self.assertIn("DungeonRun::PullHoldHealer(", hold)
        self.assertIn("healer->GetPositionX(), healer->GetPositionY(), healer->GetPositionZ());", hold)
        self.assertIn("positions[\"stay\"] = stay;", hold)
        self.assertIn("positions[\"pull hold\"] = hold;", hold)
        self.assertIn("RunPullHolds()[healer->GetGUID()] = tank->GetGUID();", hold)
        # ... released when the tank leaves the reach or the sight only once the pull has landed (#947: an attacker within the tank's melee
        # range, not the tank's own combat), every engine tick of the healer.
        supervise = body(ORDERS, "void SuperviseRunPullHealer(Player* bot, PlayerbotAI* ai)", "\n}\n")
        self.assertIn("DungeonRun::PullHoldHealerKeep(yd, sight, pullLanded)", supervise)
        self.assertIn('ai->EndPullWindow("healer-out-of-reach");', supervise)
        self.assertIn("SuperviseRunPullHealer(bot, ai);", ORDERS)
        # The old 319 stand (9 yd behind the tank's spot at order time) is gone. The chat path's stand is one shared
        # function (its caller, commands/Commander.cpp, is not in this module any more; see the pin below):
        # declared once and asking the policy for the point instead of deriving it itself.
        self.assertNotIn("HoldPullHealersBehindTheTank", PULL_ACTIONS + PULL_HEADER + ORDERS)
        self.assertEqual(PULL_HEADER.count("bool FindPullHealerStand(Player* lead, Unit* target, Player* healer, float& x, float& y, float& z);"), 1)
        self.assertEqual(PULL_ACTIONS.count("bool ai::FindPullHealerStand("), 1)
        stand = body(PULL_ACTIONS, "bool ai::FindPullHealerStand(", "\n}\n")
        self.assertIn("TortoiseBots::DungeonRun::HealerBackPoint(leadX, leadY, target->GetPositionX(), target->GetPositionY(), back, px, py)", stand)
        self.assertIn("{TortoiseBots::DungeonRun::kHealerBackYd, TortoiseBots::DungeonRun::kHealerBackYd * 0.5f}", stand)
        # The pure rules and the knob.
        self.assertIn("TB_RUN_FN PullHoldSpot PullHoldHealer(", POLICY)
        self.assertIn("inline bool PullHoldHealerStillHeld(float ydToTank, bool sightToTank)", POLICY)
        self.assertIn('config.GetBoolDefault("AiPlayerbot.DungeonRunPullHoldHealer", true)', CONFIG)

    @unittest.skipUnless(COMMANDS_FILE.is_file(),
        "the chat command layer (commands/Commander.cpp) left the module with PR #364 (commit d2abbb87b); "
        "the shared stand has no in-repo caller until it returns")
    def test_the_chat_pull_asks_the_shared_stand(self):
        chat = body(COMMANDS_FILE.read_text(), "bool HealerPullStand(", "\n}\n")
        self.assertIn("return ai::FindPullHealerStand(lead, target, healer, ox, oy, oz);", chat)
        self.assertNotIn("HealerBackPoint(", chat)

    def test_a_dead_lead_is_off_the_map_only_away_from_the_plan_map(self):
        counts = body(POLICY, "TB_RUN_FN bool LeadCountsOffMap(", "\n}\n")
        self.assertIn("if (!alive)", counts)
        self.assertIn("return leadMap != planMap;", counts)
        self.assertIn("return teleportMap != planMap;", counts)
        running = body(RUN, "    // ---- running ----", "std::string who, verb;")
        self.assertIn("DungeonRun::LeadCountsOffMap(", running)
        self.assertIn("PauseLeadOffMap(run, plan->map);", running)
        # #1265: the silent wait covers a living lead mid-teleport / out of the world on its way to the plan's map too;
        # away from it the pause goes out. The lead is read connected so its teleport destination is seen out of the world.
        self.assertIn("bool const leadUnreadableOnPlan = leadConnected && (!leadConnected->IsInWorld() || leadConnected->IsBeingTeleported()) &&", running)
        self.assertIn("LeadTravelMap(leadConnected) == plan->map;", running)
        self.assertIn("Player* const leadConnected = ObjectAccessor::FindConnectedPlayer(rec.leader);", RUN)
        facts = body(RUN, "    DungeonRun::Facts facts;\n    if (!ReadFacts(", "DungeonRun::ApplyPlayerFacts(facts);")
        self.assertIn("if (leadUnreadableOnPlan)", facts)
        self.assertLess(facts.index("if (leadUnreadableOnPlan)"), facts.index("PauseLeadOffMap(run, plan->map);"))
        paused = body(RUN, "        if (run.leadOffMapPaused)", "        else if (run.ceilingPaused")
        self.assertIn("!DungeonRun::LeadCountsOffMap(", paused)

    def test_a_revived_member_walks_the_cleared_route_back(self):
        # No `follow` for a revived member while the key is on.
        revive = body(RUN_ORDERS, "OrderAnswer DoReviveParty(", "\n}\n")
        self.assertIn("bool const routeReturn = sPlayerbotAIConfig.dungeonRunReviveRouteReturn && ctx.commander.IsEmpty();", revive)
        self.assertIn("if (!routeReturn &&", revive)
        self.assertIn('batch.Add(bot, "follow", false, false);', revive)
        # The policy drives it: started from the run's fallen wait, one `walk` to the lead bot's own spot (never a plan
        # point), before the fight and regroup rules.
        self.assertIn("std::map<std::string, RouteReturn> routeReturn;", POLICY)
        tick = body(POLICY, "inline bool RouteReturnTick(", "\n}\n")
        self.assertIn("if (!f.reviveRouteReturn || r.state != State::Running || !r.plan)", tick)
        self.assertIn("r.waitFor", tick)
        self.assertIn("WalkOrder(it->first, f.leadX, f.leadY, f.leadZ)", tick)
        self.assertIn("route return: ", tick)
        self.assertIn('order = "stay " + who;', tick)
        self.assertIn("f.routeReturnStallMs", tick)
        # No way to the lead bot for the stall budget: the member is brought to it by the run's own teleport, hosts bots only.
        self.assertIn('order = "bring " + who;', tick)
        self.assertIn("kRouteReturnBringTries", tick)
        self.assertIn("!f.players.empty()", tick)
        bring = body(RUN_ORDERS, "OrderAnswer DoBring(", "\n}\n")
        self.assertIn('if (!ctx.fromRun)', bring)
        self.assertIn("if (!IsHostBot(bot))", bring)
        self.assertIn("h4::TeleportBotNextTo(bot, lead, false, rec)", bring)
        self.assertIn("case od::Verb::Bring:", RUN_ORDERS)
        self.assertIn('if (verb == "bring")', ORDERS_PURE)
        tick_at = POLICY.index("inline std::string TickBody(Run& r, const Facts& f, std::uint32_t dt, const RestLines& lines, bool combatForRounds)\n{")
        body_of_tick = POLICY[tick_at:]
        self.assertIn("if (RouteReturnTick(r, f, dt, order))", body_of_tick)
        self.assertLess(body_of_tick.index("if (RouteReturnTick(r, f, dt, order))"), body_of_tick.index("if (r.regroup && !runBackWait && (!f.anyInCombat || graveyardReturn))"))
        # ... and the regroup holds instead of gathering the walker in (a member the revive raised at the graveyard is the
        # revive bring's and holds it the same way, #898).
        regroup = body(POLICY, "    if (r.regroup && !runBackWait && (!f.anyInCombat || graveyardReturn))\n    {\n        r.regroupMs += dt;", "r.fightMs = 0;")
        self.assertIn("if (!r.routeReturn.empty() || !r.reviveBring.empty())", regroup)
        # #898: the run's own revive raises a member at the graveyard; it drinks there and is brought to the lead bot by
        # the same `bring`, before the route return could start a walk. The facts carry whether it is still seated, and
        # the glue names the bring as the revive's in the run event.
        self.assertIn("if (ReviveBringTick(r, f, dt, order))", body_of_tick)
        self.assertLess(body_of_tick.index("if (ReviveBringTick(r, f, dt, order))"), body_of_tick.index("if (RouteReturnTick(r, f, dt, order))"))
        self.assertIn("m.resting = e.eating || bot->GetStandState() != UNIT_STAND_STATE_STAND;", FACTS)
        self.assertIn("run.bringWhy", RUN)
        # A released ghost is not a member the run's revive raised (it is left alone), so the covered set skips it.
        self.assertIn("e.ghost = bot->HasPlayerFlag(PLAYER_FLAGS_GHOST);", FACTS)
        self.assertIn("f.ghostNames.push_back(e.name);", FACTS_PURE)
        # The host's own self-recover revive goes out through the executor too: it arms the same covered set.
        self.assertIn("DungeonRun::RevivePartySent(run, facts);", RUN)
        # A walk that cannot move does not pause the run: the point is passed, then the gather takes the member.
        self.assertNotIn("Pause(r, \"route return: \" + who + \" made no", tick)
        # A fight of its own (the party not in it) is no pause: the tank is sent at the enemy (#790); only the fight ceiling stops the member.
        self.assertIn('order = "attack " + std::to_string(enemy->guid) + " " + tank;', tick)
        self.assertIn('order = "stay " + who;', tick)   # reached only when the fight lasts routeReturnFightCeilingMs with the enemy losing no health
        self.assertIn("f.routeReturnFightCeilingMs", tick)
        self.assertIn("r.routeReturnFailed.insert(who)", tick)
        self.assertIn("r.routeReturnFailed.count(name) || r.reviveBring.count(name))", tick)  # ... and a failed walk is not started again (with the summon-route resume check before it)
        # The single-member stop the fight rule sends.
        self.assertIn('if (verb == "stay")', ORDERS_PURE)
        self.assertIn("out.bot = args[0];", body(ORDERS_PURE, 'if (verb == "stay")', "if (verb == \"rest\""))
        self.assertIn("DoPartyWide(ctx, party, order, nowMs, [](Player*) { return std::string(\"stay\"); }, p.bot);", RUN_ORDERS)
        # The facts carry the key's values, read from the config.
        self.assertIn("bool reviveRouteReturn = false;", POLICY)  # the do-less default for a bare Facts
        self.assertIn('config.GetBoolDefault("AiPlayerbot.DungeonRunReviveRouteReturn", true)', CONFIG)
        self.assertIn('config.GetIntDefault("AiPlayerbot.DungeonRunRouteReturnStallSec", 60)', CONFIG)
        self.assertIn('config.GetFloatDefault("AiPlayerbot.DungeonRunRouteReturnFarYd", 30.0f)', CONFIG)
        self.assertIn("c.routeReturnFarYd = sPlayerbotAIConfig.dungeonRunRouteReturnFarYd;", FACTS)
        self.assertIn("f.routeReturnFarYd = c.routeReturnFarYd;", FACTS_PURE)
        # A summon walk refused beyond ReactDistance walks the party's cleared points under the same tick, one `walk` per
        # point (the plan-point machinery stays for that fallback), and one `walk`'s reach skips a point it cannot walk.
        self.assertIn("NearestRoutePoint", POLICY)
        self.assertIn("WalkOrder(it->first, point.x, point.y, point.z)", tick)
        self.assertIn("float moveReachYd = 0.0f;", POLICY)
        self.assertIn("c.moveReachYd = sPlayerbotAIConfig.reactDistance;", FACTS)
        self.assertIn("f.moveReachYd = c.moveReachYd;", FACTS_PURE)
        # Start only far from the party or at the entrance; the stall clock stays still while the walk is held for a fight.
        self.assertIn("m->yd >= f.routeReturnFarYd", tick)
        self.assertIn("if (f.anyInCombat)\n            it->second.ms = r.runMs;", tick)
        # The player-led driver switches the route return off (one place): its walk would be dropped and its points passed.
        self.assertIn("f.reviveRouteReturn = false;", body(PLAYER_LED, "    DungeonRun::Facts f = in;", "    if (a.read)"))

    def test_a_run_member_is_never_evicted_and_off_map_is_seen(self):
        # The lease answer: a live run's member or leader is a Dungeon crew, which the abandoned sweep exempts.
        self.assertIn("bool LiveRunMember(ObjectGuid bot);", RUN_HEADER)
        self.assertIn("bool LiveRunMember(ObjectGuid bot)", RUN_HEADER)
        live = body(RUN, "bool LiveRunMember(ObjectGuid bot)", "\n}\n")
        self.assertIn("rec->leader == bot || rec->bound.count(bot)", live)
        self.assertIn("if (TortoiseBots::h3::CommanderGuid(guid).IsEmpty() && !TortoiseBots::run::LiveRunMember(guid))", OWNERSHIP)
        # The sighting the next live run needs: one event per member per time it is seen alive off the plan's map.
        self.assertIn('Note(rec, nowMs, "off-map", current, why);', RUN)
        self.assertIn("std::set<std::string> offPlanSeen;", RUN_HEADER)
        self.assertIn("off-map", RUN_HEADER)
        # A paused run reads no facts, and still writes the sighting (from the party itself).
        observe = body(RUN, "void Observe(RunRec& rec", "\n}\n")
        self.assertIn("run.state == State::Paused && plan", observe)
        self.assertIn("NoteOffMap(rec, nowMs, current, std::move(offNow));", observe)
        self.assertLess(observe.index("run.state == State::Paused && plan"), observe.index("if (run.phase == Phase::Rest"))

    def test_dead_lead_comments_say_where_the_lead_stands(self):
        # Nothing in the glue says a dead lead counts as back or off the map "wherever it stands" (the rule is the plan's map).
        self.assertNotIn("a dead lead bot counts as back", RUN)
        self.assertNotIn("A DEAD lead bot is not off the map wherever it stands", RUN)

    def test_one_movement_owner_and_summon_walk_budgets(self):
        # Route-returning or active summon-walk members never get overwritten by `follow` or `summon`.
        do_move = body(RUN_ORDERS, "OrderAnswer DoMove(", "\n}\n")
        self.assertIn("IsRouteOrWalkOwned(ctx, bot)", do_move)
        revive = body(RUN_ORDERS, "OrderAnswer DoReviveParty(", "\n}\n")
        self.assertIn("IsRouteOrWalkOwned(ctx, bot)", revive)
        issue = body(RUN_ORDERS, "OrderAnswer IssueOrder(", "\n}\n")
        self.assertIn("IsRouteReturnOwned(ctx, target)", issue)
        # Policy summon-to-walk paths skip route-return members and carry walking-time budgets.
        self.assertIn("inline bool MemberQualifiesForRouteReturn(", POLICY)
        self.assertIn("inline std::uint32_t SummonWalkBudgetMs(", POLICY)
        for fn in ("SummonRevived", "SummonStraggler", "SummonStuckInRegroup", "StragglerLadderTick",
                   "RunawaySummon", "WedgedSummon", "SummonHeldToLead"):
            self.assertIn("MemberQualifiesForRouteReturn(", body(POLICY, f"inline bool {fn}(", "\n}\n"))
        self.assertIn("r.routeReturn.count(name)", body(POLICY, "inline bool QueueFetch(", "\n}\n"))
        self.assertIn("r.routeReturn.count(m.name)", body(POLICY, "inline bool FarReturnTick(", "\n}\n"))
        self.assertIn("triesIt->second >= kStrandSummonTries",
                      body(POLICY, "inline bool StrandedTeleportTick(", "\n}\n"))


    def test_a_revive_bring_member_keeps_its_move_against_the_runs_own_orders(self):
        # The run's own second `revive party` (a member still dead, the lead down) must leave a member held where it
        # stands for its graveyard bring alone, and so must the lead's come batch: a `follow` would walk it through the
        # packs the way out of the entrance crosses, past the `stay` that holds it.
        owned = body(RUN_ORDERS, "bool IsRouteOrWalkOwned(Party const& ctx, Player* bot)", "\n}\n")
        self.assertIn("run.reviveBring.count(name) > 0", owned)
        self.assertIn("IsRouteOrWalkOwned(ctx, bot)", body(RUN_ORDERS, "OrderAnswer DoReviveParty(", "\n}\n"))
        self.assertIn("IsRouteOrWalkOwned(ctx, bot)", body(RUN_ORDERS, "OrderAnswer DoMove(", "\n}\n"))
        # The swim mode's revived-member watcher leaves it alone too: it makes no progress on purpose (the drink, the
        # lead bot's fight) and its `bring` is the only order that moves it.
        watcher = body(RUN, "void TeleportStuckRevived(", "\n}\n")
        self.assertIn("if (rec.run.reviveBring.count(member->GetName()))", watcher)
        self.assertLess(watcher.index("if (rec.run.reviveBring.count(member->GetName()))"),
                        watcher.index("ai::revwater::Tick(watch"))

    def test_the_runs_own_fight_orders_leave_the_held_member_alone(self):
        # The party-wide fight orders go out in exactly the lead bot's fight: `attack` (the flee chase included), `focus`
        # and the flee withdrawal's `follow` must skip a member held where it stands for its graveyard bring, route
        # return or summon walk, or it is walked off the `stay` through the packs the way out of the entrance crosses.
        self.assertIn("IsRouteOrWalkOwned(ctx, bot)", body(RUN_ORDERS, "OrderAnswer DoAttack(", "\n}\n"))
        self.assertIn("IsRouteOrWalkOwned(ctx, bot)", body(RUN_ORDERS, "OrderAnswer DoFocus(", "\n}\n"))
        party_wide = body(RUN_ORDERS, "OrderAnswer DoPartyWide(", "\n}\n")
        self.assertIn('if (verb == "follow" && IsRouteOrWalkOwned(ctx, bot))', party_wide)
        # The hold itself is a `stay`: a gated stay would leave the member free to walk.
        self.assertNotIn('verb == "stay" && IsRouteOrWalkOwned(ctx, bot)', party_wide)


if __name__ == "__main__":
    unittest.main()
