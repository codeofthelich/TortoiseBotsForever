"""The gathering node travel destination on ForeverCore (issue #302).

Free bots travel to a herb or ore node only when the host gathers on arrival (TortoiseBots.World.Professions = 1; the bot
brain cannot loot a node, UnportedFeatures GatheringLoot). The decisions are written against ForeverCore in
forever/src/host/TbHostTravelPurposes.cpp, the pure rule in host/travel/TbGatherTripPlan.h (run by
test_gather_trip_plan.cpp). As for the trainer (ClassTrainerSearch), ONE search serves the need's probe and the chooser.

Run:
  python3 -m unittest forever/tools/test_travel_gather_wiring.py
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
HOST = (ROOT / "forever/src/host/TbHostTravelPurposes.cpp").read_text()
HOST_H = (ROOT / "forever/src/host/TbHostTravelPurposes.h").read_text()
CORE = (ROOT / "forever/src/host/travel/TbTravelCore.cpp").read_text()
VALUES = (ROOT / "ai/playerbot/strategy/values/TravelValues.cpp").read_text()
PLAN = (ROOT / "forever/src/host/travel/TbGatherTripPlan.h").read_text()
SEARCH = (ROOT / "forever/src/host/travel/TbGatherNodeSearch.h").read_text()
CHOOSER = (ROOT / "ai/playerbot/strategy/actions/ChooseTravelTargetAction.cpp").read_text()
MGR = (ROOT / "ai/playerbot/TravelMgr.cpp").read_text()
BOTMGR = (ROOT / "forever/src/TbBotMgr.cpp").read_text()
CONF = (ROOT / "forever/conf/tortoisebots.conf.dist").read_text()


def function(text, signature):
    fn = text[text.index(signature):]
    return fn[:fn.index("\n}\n")]


class TravelGatherWiring(unittest.TestCase):
    def test_node_purposes_come_from_the_lock_and_only_with_professions_on(self):
        body = function(HOST, "uint32_t GameObjectPurposes(GameObjectTemplate const& info)")
        self.assertIn("if (!GatherIndexOn() || info.type != GAMEOBJECT_TYPE_CHEST)", body)
        latch = function(HOST, "bool GatherIndexOn()")
        self.assertIn("static bool const on = GatherTripsOn();", latch)
        self.assertIn("sLockStore.LookupEntry(info.GetLockId())", body)
        self.assertIn("lock->Type[i] == LOCK_KEY_SKILL", body)
        self.assertIn("GatherPurposeForLockSkill(uint32_t(SkillByLockType(LockType(lock->Index[i]))))", body)
        # The trips' own key (decision after #641; default on since #1261 proved them live), and gathering itself on.
        on = function(HOST, "bool GatherTripsOn()")
        self.assertIn('GetBoolDefault("TortoiseBots.World.GatherTrips", true)', on)
        self.assertIn('GetBoolDefault("TortoiseBots.World.Professions", true)', on)
        self.assertRegex(CONF, r"\nTortoiseBots\.World\.GatherTrips = 1\n")
        self.assertRegex(CONF, r"\nTortoiseBots\.World\.Professions = 1\n")
        # The game-object loop of the native purpose map adds them; the loader builds GatherTravelDestination from them.
        go_loop = CORE[CORE.index("for (auto const& [entry, info] : sObjectMgr->GetGameObjectTemplates())"):]
        go_loop = go_loop[:go_loop.index("return out;")]
        self.assertIn("uint32 const gather = tbhost::travel::GameObjectPurposes(info);", go_loop)
        self.assertIn("travel_errand::GameObjectPurposeFlags(", go_loop)
        self.assertIn("(gather & uint32(TravelDestinationPurpose::GatherMining)) != 0", go_loop)
        self.assertIn("(gather & uint32(TravelDestinationPurpose::GatherHerbalism)) != 0", go_loop)
        load = MGR[MGR.index("for (auto const& [entry, purpose] : tbhost::travel::PurposeMap())"):]
        self.assertRegex(load[:2500], r"case TravelDestinationPurpose::GatherMining:\s*\n\s*case TravelDestinationPurpose::GatherHerbalism:[^;]*AddDestination<GatherTravelDestination>")

    def test_need_order_and_facts(self):
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        cheap = need.index("if (char const* refusal = GatherNeedRefusal(facts))")
        probe = need.index("switch (NextProbeStep(")
        self.assertLess(cheap, probe)
        self.assertIn("facts.freeBot = sRandomBotFacade.IsFreeBot(bot);", need)
        self.assertIn("facts.realPlayerMaster = ai->HasRealPlayerMaster();", need)
        # #511: the trip is on only while the index built at start and the live key agree (off-to-on needs a restart).
        self.assertIn("facts.professionsOn = GatherTravelOn(GatherIndexOn(), GatherTripsOn());", need)
        self.assertIn("return indexBuiltOn && keyNow;", PLAN)
        self.assertIn("Turning it on needs a\n#                     restart", CONF)
        self.assertIn("facts.skillCap = bot->GetPureMaxSkillValue(skill);", need)   # the rank cap (live check of 5fed5a8ea)
        self.assertIn("return GatherTripNeeded(facts);", need)
        self.assertIn("return GatherTripWorthProbing(f) && f.nodeInReach;", PLAN)

    def test_chooser_walks_from_the_probes_candidates_and_never_searches(self):
        # Review of 4eba29dd5 (high): the chooser's own GatherNodeSearch ran inline at get() (AsyncTravelPartitions = 0
        # defers it). The gather branch now hands the chooser a ready future of the probe's collected result.
        execute = CHOOSER[CHOOSER.index("bool RequestTravelTargetAction::Execute(Event& event)"):]
        execute = execute[:execute.index("SetStatus(TravelStatus::TRAVEL_STATUS_PREPARE)")]
        branch = execute[execute.index("if (actionPurpose == TravelDestinationPurpose::GatherMining || actionPurpose == TravelDestinationPurpose::GatherHerbalism)"):]
        branch = branch[:branch.index("    else\n")]
        self.assertIn("std::promise<PartitionedTravelList> collected;", branch)
        self.assertIn("collected.set_value(tbhost::travel::GatherCandidates(bot, (uint32)actionPurpose));", branch)
        self.assertIn('*AI_VALUE(FutureDestinations*, "future travel destinations") = collected.get_future();', branch)
        for forbidden in ("GatherNodeSearch(", "GetPartitions(", "std::async(", "GetDestinations("):
            self.assertNotIn(forbidden, branch)
        cand = function(HOST, "ai::PartitionedTravelList GatherCandidates(Player const* bot, uint32 purpose)")
        self.assertIn("!it->second.answer", cand)
        self.assertIn("!OriginStillHolds(bot, it->second.origin, it->second.requestedMs, nowMs)", cand)
        self.assertIn("return it->second.candidates;", cand)
        self.assertNotIn("GatherNodeSearch(", cand)

    def test_probe_never_searches_on_the_callers_thread(self):
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        launch = need[need.index("case ProbeStep::Launch:"):need.index("case ProbeStep::UseAnswer:")]
        self.assertIn("slot.pending = std::async(std::launch::async,", launch)
        self.assertIn("GatherProbesInFlight().fetch_add(1);", launch)
        self.assertIn("~Done() { GatherProbesInFlight().fetch_sub(1); }", launch)
        # The lambda captures snapshots only: no Player, session or world object crosses the thread.
        self.assertIn("[info = ai::PlayerTravelInfo(bot), center = ai::WorldPosition(bot), purpose, window, memory]()", launch)
        self.assertEqual(need.count("GatherNodeSearch("), 1)
        self.assertNotIn(".wait()", need)
        self.assertIn("pending && FutureDone(slot.pending)", need)
        fd = function(HOST, "bool FutureDone(std::future<GatherSearchResult> const& f)")
        self.assertIn("f.wait_for(std::chrono::seconds(0)) == std::future_status::ready", fd)
        collect = need[need.index("case ProbeStep::Collect:"):need.index("case ProbeStep::Launch:")]
        self.assertLess(collect.index("guard.unlock();"), collect.index("FirstLivePass("))
        self.assertIn("ai->IsEmptyGatherSpot(position->GetMapId(), position->getX(), position->getY(),\n                            nowWorldMs)", collect)
        self.assertIn("ai->IsErrandParked(purpose, node->GetEntry(), nowWorldMs)", collect)
        self.assertIn("constexpr uint32_t kGatherProbeBudget = 2;", PLAN)

    def test_results_are_tied_to_place_session_and_time_and_reaped(self):
        # Review of 4eba29dd5 (medium 1).
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        launch = need[need.index("case ProbeStep::Launch:"):need.index("case ProbeStep::UseAnswer:")]
        self.assertIn("slot.origin = OriginOf(bot);", launch)
        self.assertIn("slot.requestedMs = nowMs;", launch)
        self.assertIn("if (slot.answeredMs && !OriginStillHolds(bot, slot.origin, slot.requestedMs, nowMs))", need)
        collect = need[need.index("case ProbeStep::Collect:"):need.index("case ProbeStep::Launch:")]
        self.assertIn("bool const held = OriginStillHolds(bot, origin, requestedMs, nowMs);", collect)
        self.assertIn("bool const answerKept = CollectedResultKept(held, ReaskAfterAreaFill(answer, areaKeysRead));", collect)
        self.assertIn("slot.answeredMs = answerKept ? nowMs : 0;", collect)
        self.assertIn("slot.retryAfterMs = answerKept ? 0 : nowMs + kGatherSearchBackoffMs;", collect)
        self.assertIn("SweepGatherProbes(nowMs);", need)
        self.assertIn("long long const nowMs = SteadyMs();", need)
        origin = function(HOST, "GatherProbeOrigin OriginOf(Player const* bot)")
        for field in ("o.map = bot->GetMapId();", "o.instance = bot->GetInstanceId();",
                      "o.session = reinterpret_cast<uintptr_t>(bot->GetSession());"):
            self.assertIn(field, origin)
        holds = function(HOST, "bool OriginStillHolds(")
        self.assertIn("ResultUsable(bot->GetMapId() == o.map, bot->GetInstanceId() == o.instance,", holds)
        self.assertIn("bot->GetExactDist(o.x, o.y, o.z), nowMs - requestedMs", holds)
        steady = function(HOST, "long long SteadyMs()")
        self.assertIn("std::chrono::steady_clock::now()", steady)
        sweep = function(HOST, "void SweepGatherProbes(long long nowMs)")
        self.assertIn("SlotReapable(pending, pending && FutureDone(it->second.pending), nowMs - it->second.touchedMs)", sweep)
        self.assertIn("kGatherSweepEveryMs", sweep)
        forget = function(HOST, "void ForgetGatherProbes(uint64_t botGuidCounter)")
        self.assertIn("GatherProbeOrphans().push_back(std::move(it->second.pending));", forget)
        self.assertNotIn(".wait()", forget)
        drain = function(HOST, "void DrainGatherProbes()")
        self.assertIn("f.wait();", drain)
        bm = ROOT.joinpath("forever/src/TbBotMgr.cpp").read_text()
        self.assertEqual(bm.count("tbhost::travel::ForgetGatherProbes("), 2)
        scripts = ROOT.joinpath("forever/src/TbScripts.cpp").read_text()
        shutdown = scripts[scripts.index("void OnShutdown() override"):]
        self.assertIn("tbhost::travel::DrainGatherProbes();", shutdown[:600])

    def test_search_gates_every_spawn_before_keeping_four(self):
        # Review of 4eba29dd5 (medium 2): no GetPartitions (it drops a template whose closest partition fails); every
        # spawn is gated, then PickSpawns keeps the nearest four, each under its own partition.
        search = function(HOST, "GatherSearchResult GatherNodeSearch(")
        self.assertNotIn("GetPartitions(", search)
        self.assertIn("sTravelMgr.GetPartitionsLock();", search)
        self.assertIn("sTravelMgr.GetPartitionsLock(false);", search)
        # #511: not onlyPossible (IsPossible judges the closest spawn and can veto the node); node rules once, the
        # location rules at each spawn.
        self.assertIn("sTravelMgr.GetDestinations(info, purpose, {}, false, window)", search)
        self.assertNotIn("IsPossible(info)", search)
        self.assertIn("dynamic_cast<ai::GatherTravelDestination const*>(dest)", search)
        self.assertIn("if (!node || !node->IsPossibleAt(info, nullptr))", search)
        self.assertIn("std::vector<ai::WorldPosition*> const spawns = node->GetPoints();", search)
        # Review of 64145bd1f (high): both location rules read the spawn's kept area key, never the terrain.
        self.assertIn("KeptAreaPosition const at(*spawn, areaKey);", search)
        self.assertIn("c.levelValid = !c.enemyHomeZone && !c.hostileTown && node->IsPossibleAt(info, &at) &&\n                ai::TravelMgr::IsLocationLevelValid(at, info, purpose);", search)   # reviews of 2de4d5ef8, a024157fd
        self.assertIn("if (!KeptAreaKey(spawn, areaKey))", search)
        self.assertIn("missing.emplace_back(c.distance, spawn);", search)
        self.assertIn("if (!sTravelMgr.AreaLevelsFrozen())", search)
        for forbidden in ("KeepAreaKey(", "SpawnWithKeptArea(", "getAreaFlag(", "GetArea(", "IsLocationLevelValid(*spawn"):
            self.assertNotIn(forbidden, search)
        possible = function(MGR, "bool GatherTravelDestination::IsPossible(const PlayerTravelInfo& info) const")
        self.assertIn("return IsPossibleAt(info, GetClosestPoint(info.getPosition()));", possible)
        at = function(MGR, "bool GatherTravelDestination::IsPossibleAt(const PlayerTravelInfo& info, WorldPosition const* point) const")
        self.assertNotIn("GetClosestPoint", at)
        self.assertIn("int32 destAreaLevel = point->GetAreaLevel();", at)
        self.assertIn("AreaTableEntry const* area = point->GetArea();", at)
        self.assertIn("WorldPosition const* focusPoint = point;", at)
        self.assertIn("for (std::size_t i : PickSpawns(candidates, window))", search)
        self.assertIn("PartitionKeyFor(candidates[i].distance, ai::travelPartitions)", search)
        self.assertIn("result.found[key].emplace_back(dest, spawns[i], candidates[i].distance);", search)
        # Review of 64145bd1f (medium 3): the worker prepares the collection's nearest-first walk; since a024157fd it holds
        # every kept spawn (no fixed prefix), bounded by the per-node caps of PickSpawns.
        self.assertIn("result.nearest = NearestFirst(std::move(walk), kept, byDistance);", search)
        self.assertLess(search.index("std::size_t const kept = walk.size();"), search.index("NearestFirst(std::move(walk), kept"))
        self.assertIn("MissingOnLoadedGrids(std::move(missing), memory.loadedGrids, kGatherAreaMissMax,", search)   # review of 80aa4eb3b
        window = function(HOST, "float GatherRequestWindow(bool masterless)")
        self.assertIn("return masterless ? kGatherRequestWindowYd : 10000.0f;", window)

    def test_collection_runs_cheap_live_checks_only(self):
        # Review of 439867098 (high 1): no destination rule (IsActive / IsPossible: closest spawn, area, terrain) on the bot's
        # thread; nearest first, stop at the first pass, bounded points, and a shared collection window.
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        collect = need[need.index("case ProbeStep::Collect:"):need.index("case ProbeStep::Launch:")]
        for forbidden in ("IsActive(", "IsPossible(", "GetDestinations(", "GetPartitions(", "IsLocationLevelValid(",
                          "GatherNodeSearch(", "GetAreaLevel(", "GetArea("):
            self.assertNotIn(forbidden, collect)
        self.assertIn("ai::TravelPointList const& points = result.nearest;", collect)
        self.assertNotIn("points.push_back(", collect)
        self.assertNotIn("for (auto const& [partition, list] : found)", collect)
        self.assertIn("answer = FirstLivePass(points.size(), [&](std::size_t i)", collect)
        # Review of 776de27c3 (medium): the cheap parked and empty lookups first, the sight test only after both pass,
        # and the standing nodes read once per collection (lazily), not one sight-list scan per candidate.
        self.assertIn("return LiveSpawnPassesInOrder(", collect)
        self.assertLess(collect.index("ai->IsErrandParked(purpose, node->GetEntry(), nowWorldMs)"),
                        collect.index("ai->IsEmptyGatherSpot("))
        self.assertLess(collect.index("ai->IsEmptyGatherSpot("), collect.index("NodeStandsAmong("))
        self.assertIn("std::optional<std::vector<StandingNode>> standing;", collect)
        self.assertIn("if (!standing)\n                                standing = StandingGatherNodes(ai);", collect)
        self.assertNotIn("GatherNodeStandsAt(", collect)
        self.assertNotIn('"nearest game objects no los"', collect)
        # The node must stand at the collected spawn itself (review of a592825b0, medium 2).
        self.assertIn("return NodeStandsAmong(*standing, uint32(-node->GetEntry()), position->getX(),", collect)
        nodes = function(HOST, "static std::vector<StandingNode> StandingGatherNodes(PlayerbotAI* ai)")
        self.assertEqual(nodes.count('"nearest game objects no los"'), 1)
        self.assertIn("(kGatherMiningPurpose | kGatherHerbalismPurpose)", nodes)
        order = PLAN[PLAN.index("inline bool LiveSpawnPassesInOrder("):]
        order = order[:order.index("\n}\n")]
        self.assertLess(order.index("parked() || empty()"), order.index("seen()"))
        self.assertIn("bool const collectAllowed = done && TakeCollectSlot(GatherCollectWindow(), nowMs);", need)
        self.assertIn("GatherProbesInFlight().load(), kGatherProbeBudget, collectAllowed, backoffActive))", need)
        self.assertNotIn("kGatherCollectPointBudget", PLAN)   # no fixed prefix (review of a024157fd)
        self.assertIn("constexpr uint32_t kGatherCollectsPerWindow = 4;", PLAN)

    def test_a_chosen_trip_is_judged_on_eligibility_not_the_probe_origin(self):
        # Review of 439867098 (high 2).
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        trip = need.index("if (OnSelectedGatherTrip(ai, purpose))")
        self.assertLess(need.index("if (char const* refusal = GatherNeedRefusal(facts))"), trip)
        self.assertLess(trip, need.index("std::unique_lock<std::mutex> guard(GatherProbeLock());"))
        self.assertIn("return GatherNeedAnswer(true, true, false);", need)
        sel = function(HOST, "bool OnSelectedGatherTrip(PlayerbotAI* ai, uint32_t purpose)")
        self.assertIn('GetValue<ai::TravelTarget*>("travel target")', sel)
        self.assertIn("uint32_t(destination->GetPurpose()) != purpose", sel)
        for status in ("TRAVEL_STATUS_READY", "TRAVEL_STATUS_TRAVEL", "TRAVEL_STATUS_WORK"):
            self.assertIn(status, sel)
        self.assertNotIn("TRAVEL_STATUS_PREPARE", sel)   # the chooser's own admission still asks the probe

    def test_value_reads_the_host_first(self):
        body = function(VALUES, "bool NeedTravelPurposeValue::Calculate()")
        host = body.index("tbhost::travel::PurposeNeeded(ai, bot, purpose)")
        compat = body.index("return TravelPurposeNeedCompat(ai, getQualifier(), activeNodeProbe);")
        self.assertLess(host, compat)
        self.assertIn("std::strtoul(getQualifier().c_str(), nullptr, 10)", body)

    def test_purpose_bits_are_pinned(self):
        self.assertIn('static_assert(kGatherMiningPurpose == uint32_t(ai::TravelDestinationPurpose::GatherMining)', HOST)
        self.assertIn('static_assert(kGatherHerbalismPurpose == uint32_t(ai::TravelDestinationPurpose::GatherHerbalism)', HOST)
        self.assertIn('kSkillMining == uint32_t(SKILL_MINING) && kSkillHerbalism == uint32_t(SKILL_HERBALISM)', HOST)

    def test_no_boss_no_ah_no_mail_here(self):
        # Boss is stopped (can fight boss needs a party; free bots are solo). AH and mailbox are another member's work.
        for text in (HOST, PLAN, SEARCH):
            self.assertNotIn("TravelDestinationPurpose::Boss", text)
            self.assertNotIn("TravelDestinationPurpose::AH", text)
            self.assertNotIn("TravelDestinationPurpose::Mail", text)
        self.assertNotIn("compat", SEARCH.lower().replace("compatible", ""))


    def test_area_keys_are_read_on_the_bots_thread_only(self):
        # Review of 64145bd1f (high): the terrain read lives in KeepAreaKey; only bot-thread code calls it.
        keep = function(HOST, "bool KeepAreaKey(ai::WorldPosition const* spawn, Map const* botMap, uint16_t& key)")
        self.assertIn("key = AreaKeyFromTerrain(*spawn,", keep)   # the terrain, not the spawn's cached area (8028ba2f7)
        self.assertIn("std::unique_lock<std::shared_mutex> guard(SpawnAreaLock());", keep)
        kept = function(HOST, "bool KeptAreaKey(ai::WorldPosition const* spawn, uint16_t& key)")
        self.assertIn("std::shared_lock<std::shared_mutex> guard(SpawnAreaLock());", kept)
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        collect = need[need.index("case ProbeStep::Collect:"):need.index("case ProbeStep::Launch:")]
        self.assertIn("TakeWindowSlot(GatherAreaFillWindow(), nowMs, kGatherAreaFillsPerWindow)", collect)
        self.assertIn("KeepAreaKey(result.missingArea[i], botMap, key)", collect)
        self.assertLess(collect.index("guard.unlock();"), collect.index("KeepAreaKey(result.missingArea[i], botMap, key)"))
        keys = (ROOT / "forever/src/host/travel/TbSpawnAreaKeys.h").read_text()
        self.assertIn("uint16 getAreaFlag() const override { return _areaKey; }", keys)
        self.assertIn("virtual uint16 getAreaFlag() const {", (ROOT / "ai/playerbot/WorldPosition.h").read_text())

    def test_a_gather_spawn_is_judged_at_itself_in_the_chooser_and_on_the_trip(self):
        # Review of 64145bd1f (medium 2): no closest-spawn verdict, no per-template cache for a herb or ore node.
        active = function(MGR, "bool GatherTravelDestination::IsActive(Player* bot, const PlayerTravelInfo& info) const")
        self.assertIn("return IsActiveAt(bot, info, GetClosestPoint(info.getPosition()));", active)
        at = function(MGR, "bool GatherTravelDestination::IsActiveAt(Player* bot, const PlayerTravelInfo& info, WorldPosition const* point) const")
        self.assertIn("if (!IsPossibleAt(info, point))", at)
        dest = function(MGR, "bool TravelTarget::IsDestinationActive()")
        self.assertIn("GatherTravelDestination::AsNode(tDestination)", dest)
        self.assertIn("tbhost::travel::SpawnWithKeptArea(wPosition, player->GetMap())", dest)
        self.assertIn("return node->IsPossibleAt(info, &at);", dest)
        self.assertIn("return node->IsActiveAt(player, info, &at);", dest)
        self.assertNotIn("tDestination->IsPossible(", dest)
        pick = CHOOSER[CHOOSER.index("GatherTravelDestination const* gatherNode = GatherTravelDestination::AsNode(destination);"):]
        pick = pick[:pick.index("if (active)")]
        self.assertIn("keptAt.emplace(tbhost::travel::SpawnWithKeptArea(position, bot->GetMap()));", pick)
        self.assertIn("active = gatherNode->IsActiveAt(bot, travelInfo, &*keptAt);", pick)
        self.assertIn("active = isActive[destination] = destination->IsActive(bot, travelInfo);", pick)


    def test_adversarial_review_of_718013e82(self):
        # Medium 1: with a spawn given, "out of reach" is that spawn's own distance, not the template's nearest spawn.
        at = function(MGR, "bool GatherTravelDestination::IsActiveAt(Player* bot, const PlayerTravelInfo& info, WorldPosition const* point) const")
        self.assertIn("bool const out = point ? (point->GetMapId() != botPos.GetMapId() || point->distance(botPos) > GetRadiusMax()) : IsOut(botPos);", at)
        self.assertNotIn("if (!IsOut(bot))", at)
        # Medium 2: the worker gets a copy of the empty-spot memory and skips remembered spawns before the pick, and the
        # pick and the walk keep room for spawns beyond sight.
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        launch = need[need.index("case ProbeStep::Launch:"):need.index("case ProbeStep::UseAnswer:")]
        self.assertIn("std::copy(std::begin(ai->emptyGatherSpots_), std::end(ai->emptyGatherSpots_), memory.emptySpots.begin());", launch)
        self.assertIn("memory.nowMs = WorldTimer::getMSTime();", launch)
        self.assertLess(launch.index("memory.nowMs"), launch.index("std::async("))
        search = function(HOST, "GatherSearchResult GatherNodeSearch(")
        self.assertIn("c.rememberedEmpty = ai::IsDeathPositionAvoided(", search)
        self.assertIn("c.inSight = InSightOfOrigin(c.distance, memory.sightYd);", search)
        self.assertLess(search.index("c.rememberedEmpty ="), search.index("PickSpawns("))
        self.assertIn("!c.rememberedEmpty", PLAN)
        # Medium 3: the node rule and the location rule share the skill test of the starter-node exception.
        possible = function(MGR, "bool GatherTravelDestination::IsPossibleAt(const PlayerTravelInfo& info, WorldPosition const* point) const")
        self.assertIn("ai::GatherOutgrownFloorApplies(skillValue)", possible)
        level = function(MGR, "bool TravelMgr::IsLocationLevelValid(")
        self.assertIn("ai::GatherOutgrownFloorApplies(info.GetCurrentSkill(SKILL_MINING))", level)
        self.assertIn("ai::GatherOutgrownFloorApplies(info.GetCurrentSkill(SKILL_HERBALISM))", level)
        self.assertIn("if ((purposeFlag & outgrownXPPurposes) && outgrownFloorPurpose && !grindZoneFloor &&", level)

    def test_live_check_of_5fed5a8ea_herbalism(self):
        # forever-test5: no herb trip in 19 min, and nothing said whether the need refused or found no node.
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        # The cap is the rank's own maximum, as the node rule reads it, never level x 5 (the weapon/defense cap): a
        # level-11 herbalist at 55/75 was refused every trip.
        self.assertIn("facts.skillCap = bot->GetPureMaxSkillValue(skill);", need)
        self.assertNotIn("GetMaxSkillValueForLevel", need)
        possible = function(MGR, "bool GatherTravelDestination::IsPossibleAt(const PlayerTravelInfo& info, WorldPosition const* point) const")
        self.assertIn("if (info.GetSkillMax((SkillType)skillId) <= skillValue)", possible)
        self.assertIn("skillMax[SKILL_HERBALISM] = player->GetPureMaxSkillValue(SKILL_HERBALISM);", MGR)
        # Every outcome of a known skill is logged: the refusal and its reason, a search started, waiting for a search
        # slot, and each collection with what it held.
        self.assertIn('"[W7] gather-need bot={} purpose={} level={} skill={}/{} {}"', HOST)
        self.assertIn('NoteGatherNeed(slot, bot, facts, std::string("answer=no reason=") + refusal, false);', need)
        self.assertIn("step=search-started", need)
        self.assertIn("step=waiting-for-a-search-slot", need)
        collect = need[need.index("case ProbeStep::Collect:"):need.index("case ProbeStep::Launch:")]
        for field in ("held={}", "spawns-kept={}", "walk={}", "area-missing={}", "area-read={}"):
            self.assertIn(field, collect)
        self.assertIn("result.missingArea.size(), areaKeysRead), true);", collect)
        # The log line goes under the probe lock and only on a change (or a collection): no line per ask.
        self.assertIn("if (!always && slot.lastNeedLog == state)", HOST)

    def test_review_of_8907ec633_parked_nodes_before_the_cut(self):
        # The worker gets the bot's errand parks with its empty-spot memory and skips a parked node before the pick, so
        # parked nodes cannot fill the bounded walk; the collection still rechecks the live parks.
        self.assertIn("std::array<ai::ErrandPark, ai::kErrandParkSlots> errandParks{};", SEARCH)
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        launch = need[need.index("case ProbeStep::Launch:"):need.index("case ProbeStep::UseAnswer:")]
        self.assertIn("std::copy(std::begin(ai->errandParks_), std::end(ai->errandParks_), memory.errandParks.begin());", launch)
        self.assertLess(launch.index("memory.errandParks.begin()"), launch.index("std::async("))
        search = function(HOST, "GatherSearchResult GatherNodeSearch(")
        self.assertIn("ai::IsErrandParked(purpose, node->GetEntry(), memory.nowMs, memory.errandParks.data(),", search)
        self.assertLess(search.index("ai::IsErrandParked("), search.index("PickSpawns("))
        self.assertLess(search.index("ai::IsErrandParked("), search.index("NearestFirst(std::move(walk), kept"))
        collect = need[need.index("case ProbeStep::Collect:"):need.index("case ProbeStep::Launch:")]
        self.assertIn("ai->IsErrandParked(purpose, node->GetEntry(), nowWorldMs)", collect)

    def test_review_of_789d83666_area_reads_on_loaded_grids_only(self):
        # High: an area read could load terrain files on the bot's thread (TerrainInfo::GetGrid loads a missing tile).
        # Medium: on a cold tile GetAreaId asks the vmap before loading it, so the first answer could miss the WMO area and
        # was kept for good. The read now happens only where the bot's own map has the spawn's grid loaded (a loaded map
        # grid holds its terrain tile, map and vmap), and nothing is kept anywhere else.
        keep = function(HOST, "bool KeepAreaKey(ai::WorldPosition const* spawn, Map const* botMap, uint16_t& key)")
        self.assertIn("botMap->GetId() == spawn->GetMapId()", keep)
        self.assertIn("botMap->IsGridLoaded(spawn->getX(), spawn->getY())", keep)
        self.assertIn("AreaReadAllowed(", keep)
        self.assertLess(keep.index("IsGridLoaded("), keep.index("AreaKeyFromTerrain("))
        self.assertLess(keep.index("return false;"), keep.index("SpawnAreaKeys().emplace(spawn, key);"))
        self.assertIn("return onBotsMap && gridLoaded;", PLAN)
        # The area reads of this file are that one and the boot fill's (review of b7b5392f0), each on a loaded grid.
        self.assertEqual(HOST.count("AreaKeyFromTerrain("), 2)
        self.assertEqual(HOST.count("getAreaFlag()"), 0)
        fill = function(HOST, "void FillGatherSpawnAreasAtBoot()")
        self.assertEqual(keep.count("AreaKeyFromTerrain(") + fill.count("AreaKeyFromTerrain("), 2)
        # Without a key or a loaded grid, the spawn's area is unknown and not kept.
        spawn_at = function(HOST, "KeptAreaPosition SpawnWithKeptArea(ai::WorldPosition const* spawn, Map const* botMap)")
        self.assertIn("if (!KeptAreaKey(spawn, key) && !KeepAreaKey(spawn, botMap, key))", spawn_at)
        self.assertNotIn("SpawnAreaKeys()", spawn_at)
        # Nothing else keeps a key: KeepAreaKey and the boot fill only.
        self.assertEqual(HOST.count("SpawnAreaKeys().emplace("), 2)
        self.assertEqual(keep.count("SpawnAreaKeys().emplace(") + fill.count("SpawnAreaKeys().emplace("), 2)

    def test_review_of_80aa4eb3b_loaded_spawns_get_their_turn(self):
        # The spawns handed back for an area read come from grids the bot's map had loaded when it asked, so 32 nearer
        # spawns in unloaded grids cannot crowd out a loaded one.
        self.assertIn("std::vector<uint32_t> loadedGrids;", SEARCH)
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        launch = need[need.index("case ProbeStep::Launch:"):need.index("case ProbeStep::UseAnswer:")]
        self.assertIn("memory.loadedGrids = LoadedGridsAround(bot, window);", launch)
        self.assertLess(launch.index("memory.loadedGrids"), launch.index("std::async("))
        around = function(HOST, "std::vector<uint32_t> LoadedGridsAround(Player* bot, float window)")
        self.assertIn("map->IsGridLoaded(id)", around)
        self.assertIn("std::sort(out.begin(), out.end());", around)
        self.assertNotIn("getAreaFlag", around)
        search = function(HOST, "GatherSearchResult GatherNodeSearch(")
        self.assertIn("MissingOnLoadedGrids(std::move(missing), memory.loadedGrids, kGatherAreaMissMax,", search)
        self.assertIn("Trinity::ComputeGridCoord(m.second->getX(), m.second->getY()).GetId()", search)
        self.assertNotIn("NearestFirst(std::move(missing)", search)
        self.assertIn("std::binary_search(loadedGrids.begin(), loadedGrids.end(), gridOf(m))", PLAN)

    def test_review_of_7ea52871e(self):
        # Medium 1: a herb or ore trip arrives at its selected spawn, not at the node's nearest one.
        update = MGR[MGR.index("if (GetStatus() == TravelStatus::TRAVEL_STATUS_TRAVEL)"):]
        update = update[:update.index("SetStatus(TravelStatus::TRAVEL_STATUS_WORK);")]
        self.assertIn("GatherTravelDestination const* gatherNode = wPosition ? GatherTravelDestination::AsNode(tDestination) : nullptr;", update)
        self.assertIn("tbhost::travel::GatherArrived(wPosition->GetMapId() == bot->GetMapId(),", update)
        self.assertIn("tDestination->GetRadiusMin())", update)
        self.assertIn(": tDestination->IsIn(bot, 0);", update)   # dev's explicit default (#525)
        self.assertIn("return sameMapAsSelected && distanceToSelectedYd <= arrivalRadiusYd;", PLAN)
        # Medium 2: a miner needs its pick for a trip, the same check as the gather errand.
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        self.assertIn("facts.hasTool = TortoiseBots::autotools::HasRequiredGatherTool(uint32_t(skill),", need)
        self.assertLess(need.index("facts.hasTool ="), need.index("GatherNeedRefusal(facts)"))
        self.assertIn('return "no-tool";', PLAN)
        prof = (ROOT / "forever/src/host/TbHostProfession.cpp").read_text()
        self.assertIn("TortoiseBots::autotools::HasRequiredGatherTool(", prof)

    def test_review_of_b7b5392f0(self):
        # Medium 1: every gather spawn's area is read once at boot, grid by grid, with the grid loaded first.
        fill = function(HOST, "void FillGatherSpawnAreasAtBoot()")
        self.assertIn("if (!GatherIndexOn())", fill)
        self.assertIn("sTravelMgr.ForEachDestinationPoint(kGatherMiningPurpose | kGatherHerbalismPurpose,", fill)
        self.assertLess(fill.index("terrain->LoadMapAndVMap(cell.first, cell.second);"), fill.index("AreaKeyFromTerrain("))
        self.assertLess(fill.index("AreaKeyFromTerrain("), fill.index("terrain->UnloadMap(cell.first, cell.second);"))
        self.assertIn("if (++sinceCleanup >= kBootFillCleanupEvery)", fill)
        # Review of b9c09a130 (high): a positive int32 elapsed time (CleanUpGrids feeds TimeTracker::Update(int32)).
        self.assertIn("terrain->CleanUpGrids(kBootFillCleanupElapsedMs);", fill)
        self.assertNotIn("numeric_limits<uint32>::max()", fill)
        self.assertIn("constexpr uint32_t kBootFillCleanupElapsedMs = uint32_t(std::numeric_limits<int32_t>::max());", PLAN)
        self.assertIn("gather spawn areas read at boot", fill)
        scripts = (ROOT / "forever/src/TbScripts.cpp").read_text()
        start = scripts[scripts.index("void OnWorldInitialized() override"):]
        start = start[:start.index("TortoiseBots::hire::AdvertiseAddonCaps();")]
        self.assertIn("tbhost::travel::FillGatherSpawnAreasAtBoot();", start)
        self.assertLess(start.index("LoadEngineConfig();"), start.index("FillGatherSpawnAreasAtBoot();"))
        self.assertEqual(scripts.count("FillGatherSpawnAreasAtBoot()"), 1)   # never on a reload
        # Medium 2: the empty-spot memory judges the selected spawn, through its kept area.
        expire = MGR[MGR.index('"The target is expiring because its gather node is gone."'):]
        expire = expire[:expire.index("SetStatus(TravelStatus::TRAVEL_STATUS_EXPIRED);")]
        self.assertIn("tbhost::travel::SpawnWithKeptArea(wPosition, bot->GetMap());", expire)
        self.assertIn("possibleHere = node->IsPossibleAt(PlayerTravelInfo(bot), &at);", expire)
        self.assertIn("ai::ShouldMarkGatherSpotEmpty(inSight, possibleHere,", expire)
        self.assertNotIn("tDestination->IsPossible(", expire)

    def test_review_of_b9c09a130_chooser_area_checks(self):
        # Medium: every area-dependent check of the pick reads a herb or ore spawn through its kept area, never the raw
        # position (whose area read can load a cold tile on the bot's thread).
        pick = CHOOSER[CHOOSER.index("GatherTravelDestination const* gatherNode = GatherTravelDestination::AsNode(destination);"):]
        pick = pick[:pick.index('"Skipping " + destination->GetTitle() + " - area level too high"')]
        self.assertIn("WorldPosition const* areaAt = keptAt ? &*keptAt : position;", pick)
        for call in ("IsEnemyHomeZoneFor(", "HasAreaFlag(", "GetArea()", "GetAreaLevel()"):
            self.assertIn("areaAt->" + call, pick)
            self.assertNotIn("position->" + call, pick)
        # The wrapper's area is the kept key: every one of those reads goes through getAreaFlag, which it overrides.
        wp = (ROOT / "ai/playerbot/WorldPosition.cpp").read_text()
        self.assertIn("AreaTableEntry const* area = sAreaTableStore.LookupEntry(getAreaFlag());", function(wp, "bool WorldPosition::isEnemyHomeZoneFor(Team team) const"))
        self.assertIn("AreaTableEntry const* areaEntry = GetArea();", function(wp, "bool WorldPosition::HasAreaFlag(const AreaFlags flag) const"))
        self.assertIn("if(GetArea())", function(wp, "int32 WorldPosition::getAreaLevel() const"))
        self.assertIn("return sAreaTableStore.LookupEntry(getAreaFlag());", function(wp, "AreaTableEntry const* WorldPosition::GetArea() const"))

    def test_review_of_2de4d5ef8(self):
        # Medium 1: a gather trip is never re-pointed by the generic refresh (unbounded GetNextPoint, no pick refusals,
        # a raw-position terrain read); it ends and the next request takes the need's bounded result.
        refresh = CHOOSER[CHOOSER.index("bool RefreshTravelTargetAction::Execute"):]
        refresh = refresh[:refresh.index("newPosition = oldDestination->GetNextPoint(")]
        self.assertIn("oldDestination->GetPurpose() == TravelDestinationPurpose::GatherHerbalism", refresh)
        self.assertIn('"A gather trip is chosen again, not refreshed."', refresh)
        self.assertLess(refresh.index("GatherHerbalism"), refresh.index("IsDestinationActive()"))
        # Medium 2: the pick's death-spot and enemy-home-zone refusals count before the 4-per-node cut.
        self.assertIn("std::array<ai::DeathAvoidSpot, ai::kDeathAvoidSpots> deathSpots{};", SEARCH)
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        launch = need[need.index("case ProbeStep::Launch:"):need.index("case ProbeStep::UseAnswer:")]
        self.assertIn("std::copy(std::begin(ai->deathAvoidSpots_), std::end(ai->deathAvoidSpots_), memory.deathSpots.begin());", launch)
        search = function(HOST, "GatherSearchResult GatherNodeSearch(")
        self.assertLess(search.index("c.deathSpotAvoided = ai::IsDeathPositionAvoided("), search.index("PickSpawns("))
        self.assertLess(search.index("c.enemyHomeZone = at.IsEnemyHomeZoneFor(info.GetTeam());"), search.index("PickSpawns("))
        self.assertIn("!c.deathSpotAvoided && !c.enemyHomeZone", PLAN)

    def test_review_of_a592825b0(self):
        # Medium 1 (and review of 42152385): a spawn the pick refuses at its route or navmesh gate is kept in the probe
        # slot with every other refusal from here (no evicting book), the stored answer is dropped, and every search
        # skips them before the 4-per-node cut.
        pick = CHOOSER[CHOOSER.index('++rejects["route"];'):]
        pick = pick[:pick.index('"Skipping " + destination->GetTitle() + " - off the navmesh"') + 400]
        self.assertEqual(pick.count("tbhost::travel::NoteGatherSpawnUnreachable(ai, bot, (uint32)destination->GetPurpose(), *position);"), 2)
        note = function(HOST, "void NoteGatherSpawnUnreachable(PlayerbotAI* ai, Player const* bot, uint32_t purpose, ai::WorldPosition const& spawn)")
        self.assertIn("slot.refused.push_back(&spawn);", note)
        self.assertIn("slot.answeredMs = 0;", note)
        self.assertNotIn("AddDeathAvoidSpot", note)
        self.assertNotIn("unreachableGatherSpots_", (ROOT / "ai/playerbot/PlayerbotAI.h").read_text())
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        self.assertIn("if (!slot.refused.empty() && !RefusalsHold(bot, slot.refusedOrigin, slot.refusedSinceMs, nowMs))", need)
        launch = need[need.index("case ProbeStep::Launch:"):need.index("case ProbeStep::UseAnswer:")]
        self.assertIn("memory.refused = slot.refused;", launch)
        search = function(HOST, "GatherSearchResult GatherNodeSearch(")
        self.assertIn("c.unreachable = std::binary_search(memory.refused.begin(), memory.refused.end(), spawn, std::less<>());", search)
        self.assertLess(search.index("c.unreachable ="), search.index("PickSpawns("))
        self.assertIn("!c.unreachable", PLAN)
        # Medium 2: a node stands at a spawn only within the spot radius of that spawn, in the collection and in
        # IsActiveAt with a spawn.
        stands = function(HOST, "bool GatherNodeStandsAt(PlayerbotAI* ai, uint32_t goEntry, ai::WorldPosition const& spawn)")
        self.assertIn("guid.GetEntry() != goEntry", stands)
        self.assertIn("NodeStandsAtSpawn(true, ai::WorldPosition(go).sqDistance2d(spawn), ai::kEmptyGatherSpotRadiusYd)", stands)
        at = function(MGR, "bool GatherTravelDestination::IsActiveAt(Player* bot, const PlayerTravelInfo& info, WorldPosition const* point) const")
        self.assertIn("return tbhost::travel::GatherNodeStandsAt(ai, goEntry, *point);", at)
        self.assertLess(at.index("GatherNodeStandsAt("), at.index('AI_VALUE(std::list<ObjectGuid>, "nearest game objects no los")'))

    def test_order_search_reads_kept_area_keys_for_nodes(self):
        # Review of 776de27c3 (high): the guild-order farm search runs on a worker with AsyncTravelPartitions; a herb or ore
        # spawn is judged there only through its kept area key (no terrain read), and one without a key is left out.
        body = function(MGR, "PartitionedTravelList TravelMgr::GetOrderZonePartitions(")
        self.assertIn("if (GatherTravelDestination::AsNode(dest))", body)
        self.assertIn("if (!tbhost::travel::KeptAreaKey(position, key))\n                    continue;", body)
        self.assertIn("kept.emplace(*position, key);", body)
        self.assertIn("AreaTableEntry const* area = judged->GetArea();", body)
        self.assertIn("if (!IsLocationLevelValid(*judged, info, purposeFlag))", body)
        self.assertNotIn("position->GetArea()", body)
        self.assertNotIn("IsLocationLevelValid(*position", body)
        self.assertLess(body.index("KeptAreaKey(position, key)"), body.index("judged->GetArea()"))

    def test_gather_trips_off_changes_nothing_from_dev(self):
        # Decision on #473 after #641: with TortoiseBots.World.GatherTrips off (default on since #1261) nothing of the trips runs.
        # No herb or ore destination exists (GameObjectPurposes adds none), so every gather-only branch in the shared code
        # (AsNode, the kept area, the arrival, the refresh exit) is never taken; the boot scan returns at once; and the
        # need answers no before the lock and before any log line, leaving the value to the compat answer as on dev.
        body = function(HOST, "uint32_t GameObjectPurposes(GameObjectTemplate const& info)")
        self.assertIn("if (!GatherIndexOn() || info.type != GAMEOBJECT_TYPE_CHEST)", body)
        self.assertLess(body.index("GatherIndexOn()"), body.index("sLockStore"))
        fill = function(HOST, "void FillGatherSpawnAreasAtBoot()")
        self.assertLess(fill.index("if (!GatherIndexOn())"), fill.index("ForEachDestinationPoint"))
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        off = need.index("if (!facts.professionsOn)")
        self.assertLess(off, need.index("GatherProbeLock()"))
        self.assertLess(off, need.index("NoteGatherNeed("))
        self.assertIn("return false;", need[off:off + 80])
        values = VALUES[VALUES.index("bool NeedTravelPurposeValue::Calculate()"):]
        self.assertIn("return TravelPurposeNeedCompat(ai, getQualifier(), activeNodeProbe);", values[:800])
        # The destination loader adds only what the purpose map says: nothing gather-shaped without the index.
        self.assertIn("uint32 const gather = tbhost::travel::GameObjectPurposes(info);", CORE)
        self.assertIn("travel_errand::GameObjectPurposeFlags(", CORE)

    def test_review_of_8028ba2f7(self):
        # Medium 1 (and review of 00ff2674b): within sight a node keeps every passing spawn; beyond sight the 4 nearest.
        self.assertNotIn("kGatherSpawnsInSightPerEntry", PLAN)
        pick = PLAN[PLAN.index("inline std::vector<std::size_t> PickSpawns("):]
        pick = pick[:pick.index("\n}\n")]
        self.assertIn("if (candidates[i].inSight)\n            kept.push_back(i);", pick)
        self.assertIn("else if (beyond < kGatherSpawnsPerEntry)", pick)
        # Medium 2: both kept-area reads ask the terrain API on the loaded tile, never the spawn's own cached area.
        fill = function(HOST, "void FillGatherSpawnAreasAtBoot()")
        self.assertIn("terrain->GetAreaId(PhasingHandler::GetEmptyPhaseShift(), mapId, x, y, z);", fill)
        keep = function(HOST, "bool KeepAreaKey(ai::WorldPosition const* spawn, Map const* botMap, uint16_t& key)")
        self.assertIn("TerrainMgr::Instance().GetAreaId(PhasingHandler::GetEmptyPhaseShift(), mapId, x, y, z);", keep)
        self.assertNotIn("getAreaFlag", fill + keep)

    def test_review_of_a024157fd(self):
        # Medium 1: the pick's hostile-town check runs in the worker before the per-node cap, from the bot's team and
        # faction template (the check's answer depends on nothing else) and only where the chooser applies it.
        need = function(HOST, "bool PurposeNeeded(PlayerbotAI* ai, Player* bot, uint32_t purpose)")
        launch = need[need.index("case ProbeStep::Launch:"):need.index("case ProbeStep::UseAnswer:")]
        self.assertIn("memory.avoidHostileTowns = sPlayerbotAIConfig.avoidHostileTowns && !ai->HasRealPlayerMaster();", launch)
        self.assertIn("memory.team = bot->GetTeam();", launch)
        search = function(HOST, "GatherSearchResult GatherNodeSearch(")
        self.assertIn("spawn->IsGuardedHostileTownForFaction(memory.team, memory.factionTemplateId, 60.0f, false);", search)
        self.assertLess(search.index("c.hostileTown ="), search.index("PickSpawns("))
        self.assertIn("!c.hostileTown", PLAN)
        pick = CHOOSER[CHOOSER.index('"Skipping " + destination->GetTitle() + " - enemy home zone"'):]
        self.assertIn("position->IsGuardedHostileTownFor(bot, 60.0f, false))", pick[:1500])   # the same radius and towns
        wp = (ROOT / "ai/playerbot/WorldPosition.cpp").read_text()
        player = function(wp, "bool WorldPosition::isGuardedHostileTownFor(Player const* bot, float radius, bool neutralTowns) const")
        self.assertIn("return IsGuardedHostileTownForFaction(bot->GetTeam(), botFaction ? botFaction->ID : 0, radius, neutralTowns);", player)
        faction = function(wp, "bool WorldPosition::IsGuardedHostileTownForFaction(Team team, uint32 factionTemplateId, float radius, bool neutralTowns) const")
        self.assertNotIn("GetReputationMgr", faction)
        self.assertNotIn("bot->", faction)   # no live Player read: a snapshot is enough
        # Medium 2: no fixed prefix in the live check; it walks until the first usable spawn.
        fp = PLAN[PLAN.index("inline bool FirstLivePass("):]
        fp = fp[:fp.index("\n}\n")]
        self.assertIn("for (std::size_t i = 0; i < count; ++i)", fp)
        self.assertNotIn("std::min(", fp)

    def test_gather_trips_finish_arrival_and_gather(self):
        # Issue #1261: gather trips keep a 5-min travel floor, flush the 1 s object cache in sight,
        # tolerate pooled same-purpose nodes, queue the arrived node on WORK, hold RPG on WORK,
        # and expire cleanly after WORK instead of sitting in 60 s cooldown.
        set_status = function(MGR, "void TravelTarget::SetStatus(TravelStatus status)")
        self.assertIn("ai::GatherTravelStatusMs(", set_status)
        self.assertIn("GatherTravelDestination::AsNode(tDestination) != nullptr", set_status)

        dest = function(MGR, "bool TravelTarget::IsDestinationActive()")
        self.assertIn('playerContext->ClearValues("nearest game objects no los")', dest)
        self.assertLess(dest.index('ClearValues("nearest game objects no los")'), dest.index("node->IsActiveAt("))

        stands = function(HOST, "bool GatherNodeStandsAt(PlayerbotAI* ai, uint32_t goEntry, ai::WorldPosition const& spawn)")
        self.assertIn("PurposeMap()", stands)
        self.assertIn("kGatherMiningPurpose | kGatherHerbalismPurpose", stands)

        check = function(MGR, "void TravelTarget::CheckStatus()")
        self.assertIn('ClearValues("travel target working")', check)
        self.assertIn("ai::ShouldExpireGatherNodeOnInactive(", check)
        self.assertIn("ai::GatherWorkHasActiveWork(", check)
        self.assertIn("if (isGatherWork && wPosition && wPosition->GetMapId() == bot->GetMapId())", check)

        move = (ROOT / "ai/playerbot/strategy/actions/MoveToTravelTargetAction.cpp").read_text()
        move_exec = function(move, "bool MoveToTravelTargetAction::Execute(Event& event)")
        self.assertIn('ai->DoSpecificAction("add gathering loot", Event("travel"), true);', move_exec)

        travel = (ROOT / "ai/playerbot/strategy/actions/TravelAction.cpp").read_text()
        travel_exec = function(travel, "bool TravelAction::Execute(Event& event)")
        self.assertIn('return ai->DoSpecificAction("add gathering loot", Event("travel"), true);', travel_exec)

        rpg = (ROOT / "ai/playerbot/strategy/actions/ChooseRpgTargetAction.cpp").read_text()
        rpg_flight = function(rpg, "bool ChooseRpgTargetAction::TravelJourneyInFlight(PlayerbotAI* ai)")
        self.assertIn("GatherTravelDestination::AsNode(travelTarget->GetDestination()) != nullptr", rpg_flight)

        add_loot = (ROOT / "ai/playerbot/strategy/actions/AddLootAction.cpp").read_text()
        add_gather = function(add_loot, "bool AddGatheringLootAction::AddLoot(Player* requester, ObjectGuid guid)")
        self.assertIn("ai::GatherHostileCheckRadius(arrivedGatherTrip, companion)", add_gather)

        loot = (ROOT / "ai/playerbot/strategy/actions/LootAction.cpp").read_text()
        do_loot = function(loot, "bool OpenLootAction::DoLoot(LootObject& lootObject)")
        self.assertIn("if (lootObject.skillId != SKILL_NONE)\n        ai->RemoveShapeshift();", do_loot)

    def test_only_spawns_that_stand_are_walked_to(self):
        # #1261: nearly every herb/ore spawn is pooled; a pool keeps a few members up, so most static spawn points are
        # empty. The pick, the gather-need probe and the walking trip all ask the map's pool and respawn state.
        live = function(HOST, "bool GatherSpawnLive(Player* bot, ai::WorldPosition const& spawn)")
        self.assertIn("map->GetPoolData().IsSpawnedObject<GameObject>(ref.spawnId)", live)
        self.assertIn("map->GetGORespawnTime(ref.spawnId)", live)
        self.assertIn("tbhost::guild_order_farm::FarmNodeLive(", live)
        self.assertIn("return !any;", live)
        self.assertIn("if (!GatherSpawnLive(bot, *position))\n                        return false;", HOST)
        self.assertIn('++rejects["notspawned"];', CHOOSER)
        self.assertIn("!tbhost::travel::GatherSpawnLive(bot, *position)", CHOOSER)
        active = function(MGR, "bool GatherTravelDestination::IsActiveAt(Player* bot, const PlayerTravelInfo& info, WorldPosition const* point) const")
        self.assertIn("if (out && point && GetEntry() <= 0 && !tbhost::travel::GatherSpawnLive(bot, *point))", active)

    def test_arrived_bot_opens_the_node_like_a_player(self):
        # #1261: lock rows are alternatives (Spell::CanOpenLock), and the server's spell LOS ignores M2 models.
        stack = (ROOT / "ai/playerbot/LootObjectStack.cpp").read_text()
        self.assertIn("ai::LockKeyItemBlocks(reqItem != 0, reqItem && bot->HasItemCount(reqItem, 1), skillId != SKILL_NONE)", stack)
        add_loot = (ROOT / "ai/playerbot/strategy/actions/AddLootAction.cpp").read_text()
        add_gather = function(add_loot, "bool AddGatheringLootAction::AddLoot(Player* requester, ObjectGuid guid)")
        self.assertIn("wo->IsWithinDistInMap(bot, INTERACTION_DISTANCE) ||", add_gather)
        self.assertIn("bot->IsWithinLOSInMap(wo, LINEOFSIGHT_CHECK_VMAP, VMAP::ModelIgnoreFlags::M2)", add_gather)


if __name__ == "__main__":
    unittest.main()
