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
        self.assertIn("group->ChangeLeader(applicant->GetGUID());", self.hooks)
        self.assertIn("HandOver(itr->second, applicant->GetGUID());", self.hooks)
        self.assertIn("BotMgr::Instance().SetMaster(member, player);", self.hooks)
        self.assertIn("group->SetLfgRoles(applicant->GetGUID(),", self.hooks)
        self.assertIn("itr->second.player = applicant->GetGUID();", self.hooks)
        self.assertIn('EndListing(listing, "the player left the group", true);', self.hooks)

    def test_takeover_releases_a_departed_member(self):
        # #1029 f3: the takeover branch releases a member that left the group before it keeps the listing.
        start = self.hooks.index("if (!listing.player.IsEmpty())")
        end = self.hooks.index('EndListing(listing, "the player left the group"', start)
        branch = self.hooks[start:end]
        departed = branch.index("DepartedMembers(listing.members")
        released = branch.index("ReleaseMember(listing, gone)")
        erased = branch.index("listing.members.erase(")
        self.assertLess(departed, released)
        self.assertLess(released, erased)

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
