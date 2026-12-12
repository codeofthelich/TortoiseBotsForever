#!/usr/bin/env python3
"""Wiring pins for the Classic Group Finder hooks.

The core calls cannot run without a server, so these pin the shape of the live side; the decisions themselves are tested
standalone by forever/tools/test_group_finder_policy.cpp and the fill policy by test_lfg_fill_policy.cpp:
  1 the hook service is a `host/TbHost*.cpp` file, which CMake compiles only with TORTOISEBOTS_SLICE1
  2 the three PlayerScript hooks are overridden with the core's own signatures
  3 a listing starts/cancels the fill timer; a search tops up the faction's bot-led listings
  4 bot-led groups are posted and removed through GroupFinderListings, never through sLFGMgr
  5 an Apply or invite adds the player with Group::AddMember, makes him leader and hands the bots to him
  6 the join hook returns false for every group the module did not list
  7 the listing bound is read from the engine config and enforced by the pure rule
  8 the fill timer, the activity table and the join rule come from TbGroupFinderPure.h
  9 the off build registers nothing through its lfg stub
 10 a release a battleground or battlefield raid blocks is kept and retried on later passes
 11 a pending release waits out a far transfer, and a binding is checked before the party ungroup
 12 every change to a listing goes through the pure takeover/release state machine (Step), and a player or bot that is
    connected but out of the world is in transit, never gone
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = ROOT / "forever/src"
HOOKS_PATH = SRC / "host/TbHostGroupFinder.cpp"
HOOKS_HEADER = SRC / "host/TbHostGroupFinder.h"
FILL_PATH = SRC / "host/TbHostLfgFill.cpp"
PURE_PATH = SRC / "host/TbGroupFinderPure.h"
OFF_PATH = SRC / "host/TbH3Off.cpp"
CONFIG_H = ROOT / "ai/playerbot/PlayerbotAIConfig.h"
CONFIG_CPP = ROOT / "ai/playerbot/PlayerbotAIConfig.cpp"
CMAKE_PATH = ROOT / "CMakeLists.txt"


def read(path):
    return pathlib.Path(path).read_text()


def strip_comments(source):
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    return re.sub(r"//[^\n]*", "", source)


class Wiring(unittest.TestCase):
    def setUp(self):
        self.hooks = read(HOOKS_PATH)
        self.header = read(HOOKS_HEADER)
        self.fill = read(FILL_PATH)
        self.pure = read(PURE_PATH)
        self.off = read(OFF_PATH)
        self.config_h = read(CONFIG_H)
        self.config_cpp = read(CONFIG_CPP)
        self.cmake = read(CMAKE_PATH)

    def taken_over_pass(self):
        start = self.hooks.index("void PruneTakenOver(")
        return self.hooks[start:self.hooks.index("// Removes listings whose leader", start)]

    def listed_pass(self):
        start = self.hooks.index("void PruneListed(")
        return self.hooks[start:self.hooks.index("// The tick over a TakenOver party", start)]

    def test_service_is_slice_only(self):
        self.assertIn('EXCLUDE REGEX "/forever/src/(slice/[^/]*|host/TbHost[^/]*)\\\\.cpp$"', self.cmake)
        self.assertRegex(HOOKS_PATH.name, r"^TbHost")
        self.assertIn("void RegisterScripts();", self.header)

    def test_player_hooks_are_the_core_hooks(self):
        self.assertIn("class GroupFinderPlayerScript final : public PlayerScript", self.hooks)
        self.assertIn(
            "void OnGroupFinderListing(Player* player, uint32 /*categoryId*/, std::vector<uint32> const& activities, bool listed) override",
            self.hooks)
        self.assertIn("void OnGroupFinderSearch(Player* searcher) override", self.hooks)
        self.assertIn("bool OnGroupFinderJoinRequest(Player* member, Player* applicant) override", self.hooks)
        self.assertIn("new GroupFinderPlayerScript();", self.hooks)

    def test_listing_starts_and_cancels_the_fill_timer(self):
        self.assertIn("lfg::StartListingFill(player, activity->id, activity->name, RoleOfPlayer(player)", self.hooks)
        self.assertIn("lfg::CancelListingFill(player);", self.hooks)
        self.assertIn("groupfinder::ArmTimer(entry.timer, S().intervalMs);", self.fill)
        self.assertIn("groupfinder::CancelTimer(itr->second.timer);", self.fill)
        self.assertIn("groupfinder::AdvanceTimer(entry.timer, diff);", self.fill)
        self.assertIn("groupfinder::TimerDue(entry.timer)", self.fill)

    def test_search_tops_up_the_bot_listings(self):
        self.assertIn("Prune();", self.hooks)
        self.assertIn("if (!HasListingFor(searcher))", self.hooks)
        self.assertIn("TryForm(searcher);", self.hooks)
        self.assertIn("ListingRoom(CountForTeam(team), s.maxListings)", self.hooks)
        self.assertIn("DungeonForLevel(searcher->GetLevel())", self.hooks)
        self.assertIn("kCrewRoles", self.hooks)
        self.assertIn("PickCandidate(facts, role, searcher->GetLevel(), teamId,", self.hooks)

    def test_bot_listings_use_the_core_board(self):
        self.assertIn("GroupFinderListings::PostBotListing(leader, 0, activities, name,", self.hooks)
        self.assertIn("GroupFinderListings::RemoveBotListing(leader)", self.hooks)
        self.assertIn("ListedActivityId(*activity)", self.hooks)
        for forbidden in ("sLFGMgr", "JoinLfg(", "UpdateProposal(", "UpdateRoleCheck("):
            self.assertNotIn(forbidden, strip_comments(self.hooks), forbidden)

    def test_join_puts_the_player_in_and_makes_him_leader(self):
        self.assertIn("group->AddMember(applicant)", self.hooks)
        self.assertIn("if (!TakeOverParty(itr, group, applicant))", self.hooks)
        begin = self.hooks.index("void BeginTakeover(")
        takeover = self.hooks[begin:self.hooks.index("// The tick over a Listed party", begin)]
        self.assertIn("HandOver(itr->second, player);", takeover)
        self.assertIn("BotMgr::Instance().SetMaster(member, player);", self.hooks)
        self.assertIn("group->SetLfgRoles(player->GetGUID(),", self.hooks)
        self.assertIn("itr->second.player = player;", takeover)
        self.assertIn('case Event::PlayerLeftParty: return "the player left the group";', self.hooks)

    def test_takeover_releases_a_departed_member(self):
        # #1029 f3: the takeover branch releases a member that left the group before it keeps the listing.
        branch = self.taken_over_pass()
        departed = branch.index("DepartedMembers(listing.members")
        released = branch.index("ReleaseMember(owner, gone,")
        queued = branch.index("QueueRelease(owner, gone)")
        erased = branch.index("listing.members.erase(")
        self.assertLess(departed, released)
        self.assertLess(queued, erased)

    def test_taken_over_listing_watches_the_players_group(self):
        # The player who took over may remove the original bot leader: that bot names neither a group nor the party, so
        # the takeover branch resolves the group from the player and only ends the listing when HE is out of it.
        branch = self.taken_over_pass()
        self.assertIn("group = TrackedParty(player, listing.group);", branch)
        self.assertNotIn("listing.leader", branch)
        self.assertIn("group->IsMember(listing.player)", branch)

    def test_a_battleground_keeps_the_taken_over_party(self):
        # The core parks the player's party in GetOriginalGroup() while a battleground raid holds him. Both references
        # are checked for the listing's group, so entering a battleground neither ends the listing nor releases bots,
        # and leaving the party afterwards still ends it.
        start = self.hooks.index("Group* TrackedParty(Player* player, ObjectGuid const& groupGuid)")
        body = self.hooks[start:self.hooks.index("// Removes listings whose leader", start)]
        self.assertIn("player->GetOriginalGroup()", body)
        self.assertIn("group->isBGGroup()", body)
        self.assertIn("group->isBFGroup()", body)
        self.assertEqual(body.count("group->GetGUID() == groupGuid"), 2)
        self.assertIn("group = TrackedParty(player, listing.group);", self.taken_over_pass())

    def test_a_release_a_raid_blocks_is_retried(self):
        # A battleground or battlefield raid holds the bot until the match ends, so its release cannot run now. That
        # release is queued and retried on later passes instead of going with the member's record: dropped once, the bot
        # would stay mastered to the player who removed it and never come back to the free pool.
        start = self.hooks.index("bool HandBackMember(Owner const& owner, ObjectGuid member)")
        body = self.hooks[start:self.hooks.index("void ReleaseBots(", start)]
        raid = body.index("isBGGroup()")
        self.assertRegex(body[raid:raid + 90], r"isBFGroup\(\)\)\)\s+return false;")
        bots_start = self.hooks.index("void ReleaseBots(Listing& listing)")
        bots = self.hooks[bots_start:self.hooks.index("void EndListing(", bots_start)]
        self.assertIn("!ReleaseMember(owner, member,", bots)
        self.assertIn("QueueRelease(owner, member);", bots)
        queue = self.hooks.index("void RetryPendingReleases()")
        self.assertIn("TryPendingRelease(itr->second)", self.hooks[queue:])
        retry = self.hooks.index("bool TryPendingRelease(PendingRelease const& pending)")
        retry_body = self.hooks[retry:queue]
        self.assertIn("ReleaseStepFor(facts)", retry_body)
        self.assertIn("ReleaseStep::Wait", retry_body)
        self.assertIn("HandBackMember(pending.owner, pending.member)", retry_body)
        prune = self.hooks.index("void Prune()")
        self.assertIn("RetryPendingReleases();", self.hooks[prune:])
        update = self.hooks[self.hooks.index("void Update(std::uint32_t diff)"):
                            self.hooks.index("class GroupFinderWorldScript")]
        self.assertEqual(update.count("Prune();"), 1)   # the queue drains with the fill switched off too
        shutdown = self.hooks[self.hooks.index("void OnShutdown() override"):]
        self.assertIn("S().pending.clear();", shutdown)

    def test_a_release_survives_a_far_transfer(self):
        # ObjectAccessor::FindPlayer hides a player between worlds, so a prune pass during the battleground exit worldport
        # must not read the bot as logged out: its session still exists, and the pending release waits for the
        # acknowledgement. Ditto the immediate release, which then queues instead of reporting the bot gone.
        start = self.hooks.index("bool HandBackMember(Owner const& owner, ObjectGuid member)")
        body = self.hooks[start:self.hooks.index("void ReleaseBots(", start)]
        self.assertIn("if (!bot || !bot->IsInWorld())", body)
        self.assertIn("return !BotMgr::Instance().IsBot(member);", body)
        retry = self.hooks.index("bool TryPendingRelease(PendingRelease const& pending)")
        retry_body = self.hooks[retry:self.hooks.index("void RetryPendingReleases()")]
        self.assertIn("FactsFor(pending.owner, pending.member)", retry_body)
        shared = self.hooks[self.hooks.index("ReleaseFacts FactsFor("):self.hooks.index("void DropForcedRole(")]
        self.assertIn("facts.loggedIn = BotMgr::Instance().IsBot(member);", shared)
        self.assertIn("facts.inWorld = inWorld;", shared)

    def test_release_keeps_another_masters_binding(self):
        # A commander bind can change the master without changing the party, and BotMgr::Ungroup clears the master with
        # the party: the ownership check must come before the ungroup, or the listing wipes that binding.
        start = self.hooks.index("bool HandBackMember(Owner const& owner, ObjectGuid member)")
        body = self.hooks[start:self.hooks.index("void ReleaseBots(", start)]
        checked = body.index("!OwnsMaster(owner, master)")
        ungrouped = body.index("BotMgr::Instance().Ungroup(member)")
        self.assertLess(checked, ungrouped)

    def test_release_only_touches_the_listings_party(self):
        # A battleground or battlefield raid a bot sits in is never ungrouped: only the group saved in the listing.
        start = self.hooks.index("bool HandBackMember(Owner const& owner, ObjectGuid member)")
        body = self.hooks[start:self.hooks.index("void ReleaseBots(", start)]
        self.assertIn("botGroup->isBGGroup()", body)
        self.assertIn("botGroup->isBFGroup()", body)
        self.assertIn("botGroup->GetGUID() != owner.group", body)
        self.assertIn("if (!botGroup)", body)

    def test_takeover_moves_the_party_off_the_leaders_key(self):
        # A removed leader is a free bot again and may lead a new crew. The takeover hands its key back: the party is
        # tracked by its group, so a second listing under that bot registers and answers applies while the first party
        # stays together, and each party is pruned in its own pass.
        moved = self.hooks.index("Listing taken = std::move(itr->second);")
        erased = self.hooks.index("s.listings.erase(itr);", moved)
        keyed = self.hooks.index("s.takenOver[taken.group.GetCounter()] = std::move(taken);", erased)
        self.assertLess(erased, keyed)
        self.assertLess(moved, erased)
        prune = self.hooks.index("void Prune()")
        self.assertIn("for (auto itr = s.takenOver.begin(); itr != s.takenOver.end();)\n        PruneTakenOver(itr);",
                      self.hooks[prune:])
        self.assertIn("auto itr = S().listings.find(leaderGuid.GetCounter());", self.hooks)

    def test_a_new_crew_registers_before_it_is_published(self):
        # The board must not show a crew the module cannot track: the leader's key is taken first, and a taken key rolls
        # the fresh party back instead of leaving an untracked listing that answers no apply and escapes the bound.
        start = self.hooks.index("bool TryForm(Player* searcher)")
        body = self.hooks[start:self.hooks.index("void Update(std::uint32_t diff)", start)]
        registered = body.index("registered = s.listings.emplace(leaderGuid.GetCounter(), listing).second;")
        published = body.index("GroupFinderListings::PostBotListing(leader, 0, activities, name,")
        self.assertLess(registered, published)
        self.assertIn("Event::RelistAttempt).act != Act::Refuse", body[:registered])
        refusal = body[registered:published]
        self.assertIn("if (!registered)", refusal)
        self.assertIn("Rollback(picked);", refusal)

    def test_a_taken_over_party_ends_without_touching_the_board(self):
        # Its board entry went when the player joined: ending it later must not remove a new listing posted under the
        # same bot, and the log names the player who held the party.
        start = self.hooks.index("void EndListing(Listing& listing, char const* why, bool releaseBots, bool boardDown)")
        body = self.hooks[start:self.hooks.index("std::uint32_t CountForTeam", start)]
        self.assertIn("ObjectGuid const owner = listing.player.IsEmpty() ? listing.leader : listing.player;", body)
        # The transition says whether the board entry goes (TakesBoardDown), and the lookup finds a leader between worlds.
        self.assertIn("if (ownerPlayer && boardDown)", body)
        self.assertIn("ObjectAccessor::FindConnectedPlayer(owner)", body)
        self.assertNotIn("ObjectAccessor::FindPlayer(", body)
        self.assertIn("GroupFinderListings::RemoveBotListing(ownerPlayer);", body)
        by_table = self.hooks[self.hooks.index("void EndByTable("):self.hooks.index("// A player leads the bot-led party now")]
        self.assertIn("TakesBoardDown(phase, step)", by_table)

    def test_taken_over_bots_are_released_from_the_player(self):
        # After a takeover every listed bot is mastered to the player, so the release must accept him as the owner:
        # otherwise a bot the player removes stays mastered and never returns to the free pool.
        start = self.hooks.index("bool HandBackMember(Owner const& owner, ObjectGuid member)")
        end = self.hooks.index("ReleaseFacts FactsFor(", start)
        body = self.hooks[start:end]
        owns = self.hooks.index("bool OwnsMaster(Owner const& owner, ObjectGuid master)")
        self.assertIn("(master == owner.leader || (!owner.player.IsEmpty() && master == owner.player))",
                      self.hooks[owns:start])
        self.assertEqual(body.count("OwnsMaster(owner, master)"), 2)   # ungrouped and before the party ungroup

    def test_every_change_goes_through_the_state_machine(self):
        # Ending, taking over, releasing departed bots, refusing a re-listing and a join each read Step()'s act: no pass
        # decides on its own, so a worldport or a battleground transfer cannot reach a release path the table denies.
        for fragment in ("ClassifyListed(facts)", "Step(Phase::Listed, event)", "ClassifyTakenOver(facts)",
                         "Step(Phase::TakenOver, event)", "step.act == Act::EndRelease",
                         "Step(Phase::Listed, Event::PlayerApplied).act != Act::Takeover"):
            self.assertIn(fragment, self.hooks, fragment)
        self.assertEqual(self.hooks.count("EndListing("), 2)   # its definition and EndByTable, the one caller
        self.assertEqual(self.hooks.count("EndByTable("), 7)   # definition, the two prunes, switched off x2, shutdown x2
        for call in ("EndByTable(listing, Phase::Listed, Event::FillSwitchedOff);",
                     "EndByTable(listing, Phase::TakenOver, Event::FillSwitchedOff);",
                     "EndByTable(listing, Phase::Listed, Event::ServerShutdown);",
                     "EndByTable(listing, Phase::TakenOver, Event::ServerShutdown);"):
            self.assertIn(call, self.hooks, call)
        listed = self.listed_pass()
        self.assertIn("act == Act::Takeover", listed)
        self.assertIn("TakeOverParty(itr, group, ObjectAccessor::FindPlayer(player))", listed)
        taken = self.taken_over_pass()
        self.assertIn("step.act == Act::ReleaseDeparted", taken)
        self.assertIn("EndByTable(listing, Phase::TakenOver, event);", taken)
        for name in ("enum class Phase", "enum class Event", "inline Transition Step(Phase phase, Event event)",
                     "inline Event ClassifyListed(", "inline Event ClassifyTakenOver("):
            self.assertIn(name, self.pure, name)

    def test_a_player_in_transit_is_not_a_player_who_left(self):
        # r5: a far teleport takes the player out of the world and ObjectAccessor::FindPlayer then returns null. The taken-over
        # pass reads the connected lookup, tells Transit from Gone, and a Transit pass ends and releases nothing.
        taken = self.taken_over_pass()
        self.assertIn("ObjectAccessor::FindConnectedPlayer(listing.player)", taken)
        self.assertNotIn("ObjectAccessor::FindPlayer(", taken)
        self.assertIn("PresenceOf(player != nullptr, player && player->IsInWorld())", taken)
        self.assertIn("if (facts.player == Presence::Present)", taken)   # the groups are only read in the world
        # Ending is decided by the table, and the table keeps a transit event whole.
        self.assertIn("if (step.next == Phase::Ended)", taken)
        listed = self.listed_pass()
        self.assertIn("ObjectAccessor::FindConnectedPlayer(listing.leader)", listed)
        self.assertIn("ObjectAccessor::FindConnectedPlayer(member)", listed)
        self.assertIn("facts.memberInTransit = true;", listed)

    def test_a_pending_release_a_player_took_back_is_forgotten(self):
        retry = self.hooks.index("bool TryPendingRelease(PendingRelease const& pending)")
        body = self.hooks[retry:self.hooks.index("void RetryPendingReleases()")]
        facts = self.hooks[self.hooks.index("ReleaseFacts FactsFor("):self.hooks.index("void DropForcedRole(")]
        self.assertIn("facts.rejoined = listingGroup && TracksParty(owner.group);", facts)
        self.assertIn("facts.partyKept = facts.rejoined && !tracked;", facts)
        # A bot taken back into a party still tracked goes back on its roster, so the party's later cleanup frees it.
        reclaim = body[body.index("if (step == ReleaseStep::Reclaim)"):]
        self.assertIn("tracked->members.push_back(pending.member);", reclaim)
        self.assertIn("bool TracksParty(ObjectGuid const& group)", self.hooks)

    def test_switching_the_fill_off_keeps_a_rejoined_bot(self):
        # EndKeep clears the taken-over record, so the party's GUID is remembered while a pending release could meet it: a
        # bot removed during a battleground and taken back before the retry is the player's, not the listing's.
        by_table = self.hooks[self.hooks.index("void EndByTable("):self.hooks.index("// A player leads the bot-led party now")]
        self.assertIn("if (step.act == Act::EndKeep)", by_table)
        self.assertIn("S().keptParties.insert(listing.group.GetCounter());", by_table)
        tracks = self.hooks[self.hooks.index("bool TracksParty("):self.hooks.index("Owner OwnerOf(")]
        self.assertIn("S().keptParties.find(group.GetCounter())", tracks)
        retry = self.hooks[self.hooks.index("void RetryPendingReleases()"):self.hooks.index("// Followers first")]
        self.assertIn("s.keptParties.erase(itr)", retry)
        self.assertIn("S().keptParties.clear();", self.hooks[self.hooks.index("void OnShutdown() override"):])

    def test_every_path_into_taken_over_transfers_leadership_first(self):
        # r8: the hook and the prune pass share ONE takeover operation. It checks the player is in the world and in the
        # listing's own group, makes him leader, and confirms it BEFORE the bots are rebound, the board entry goes or the
        # party is recorded; BeginTakeover has no other caller.
        self.assertEqual(self.hooks.count("BeginTakeover("), 2)   # its definition and TakeOverParty, the only caller
        self.assertEqual(self.hooks.count("TakeOverParty("), 3)   # definition, the join hook, the prune pass
        start = self.hooks.index("bool TakeOverParty(")
        body = self.hooks[start:self.hooks.index("// The tick over a Listed party", start)]
        self.assertIn("if (!TakeoverMayBegin(facts))", body)
        for fragment in ("player->IsInWorld()", "group->GetGUID() == itr->second.group", "group->IsMember(player->GetGUID())",
                         "group->ChangeLeader(player->GetGUID());"):
            self.assertIn(fragment, body, fragment)
        changed = body.index("group->ChangeLeader(")
        confirmed = body.index("facts.leads = group->IsLeader(player->GetGUID());", changed)
        begun = body.index("BeginTakeover(itr, player->GetGUID());")
        self.assertLess(changed, confirmed)
        self.assertLess(confirmed, begun)
        self.assertLess(body.index("TakeoverMayBegin(facts)"), begun)
        self.assertNotIn("ChangeLeader", self.hooks[self.hooks.index("bool OnGroupFinderJoinRequest"):])
        # The prune pass leaves the listing Listed (and in its map) when the takeover did not complete.
        listed = self.listed_pass()
        self.assertIn("auto const next = std::next(itr);", listed)
        self.assertIn("itr = next;", listed)

    def test_ownership_is_checked_before_the_kit_is_touched(self):
        # r9: ReleaseMember asks the pure ListingOwns before DropForcedRole, so a bot another master or party holds keeps its
        # role and movement; a reclaimed bot (role already put back) is cleaned up without a second role write and holds no role.
        start = self.hooks.index("bool ReleaseMember(Owner const& owner, ObjectGuid member, bool roleHeld)")
        body = self.hooks[start:self.hooks.index("bool RoleReclaimed(", start)]
        self.assertLess(body.index("ListingOwns(FactsFor(owner, member))"), body.index("DropForcedRole(owner, member);"))
        self.assertIn("if (roleHeld)", body)
        self.assertIn("!RoleReclaimed(listing, member)", self.hooks)
        self.assertIn("tracked->reclaimed.push_back(pending.member);", self.hooks)
        holds = self.hooks[self.hooks.index("bool ListingHoldsBot("):]
        self.assertIn("!RoleReclaimed(listing, guid)", holds)
        keep = self.hooks[self.hooks.index("void EndByTable("):self.hooks.index("// A player leads the bot-led party now")]
        self.assertIn("DropForcedRole(owner, member);", keep)   # fill switched off: the party stays, the roles go back

    def test_the_join_hook_checks_the_listings_group(self):
        self.assertIn("group->GetGUID() == listing.group && group->IsLeader(leaderGuid)", self.hooks)

    def test_join_only_answers_module_groups(self):
        # The tracked leader is looked up before anything is judged, and an unknown group is left alone silently.
        owned = self.hooks.index("auto itr = S().listings.find(leaderGuid.GetCounter());")
        ignored = self.hooks.index("if (itr == S().listings.end())", owned)
        judged = self.hooks.index("JoinRefusal const refusal = JoinRefusalFor(facts);", ignored)
        self.assertLess(owned, ignored)
        self.assertLess(ignored, judged)
        self.assertIn("if (itr == S().listings.end())\n            return false;", self.hooks)

    def test_listing_bound_is_a_wired_config_key(self):
        self.assertIn("uint32 groupFinderMaxBotListings = 2;", self.config_h)
        self.assertIn('config.GetIntDefault("AiPlayerbot.GroupFinderMaxBotListings", 2)', self.config_cpp)
        self.assertIn("sPlayerbotAIConfig.groupFinderMaxBotListings", self.hooks)
        self.assertIn("std::clamp<std::uint32_t>(sPlayerbotAIConfig.groupFinderMaxBotListings, 0, 10)", self.hooks)
        self.assertNotRegex(self.hooks, r'sConfigMgr->Get(?:Bool|Int|Float|String)Default')

    def test_decisions_come_from_the_pure_header(self):
        for call in ("FillTimer", "ArmTimer", "CancelTimer", "AdvanceTimer", "TimerDue", "ListingRoom",
                     "JoinRefusalFor", "DungeonForLevel", "ListedActivityId", "LevelInBand"):
            self.assertIn(call, self.pure, call)
        self.assertIn('#include "host/TbGroupFinderPure.h"', self.hooks)
        self.assertIn('#include "host/TbGroupFinderPure.h"', self.fill)
        self.assertIn("JoinRefusal const refusal = JoinRefusalFor(facts);", self.hooks)
        self.assertIn("ListingRoom(CountForTeam(team), s.maxListings)", self.hooks)

    def test_registration_and_off_build(self):
        self.assertIn("groupfinder::RegisterScripts();", self.fill)
        self.assertIn("void RegisterScripts()\n{\n    new GroupFinderWorldScript();\n    new GroupFinderPlayerScript();\n}",
                      self.hooks)
        self.assertIn("void RegisterScripts() { }", self.off)


if __name__ == "__main__":
    unittest.main()
