#!/usr/bin/env python3
"""Wiring pins for #1283's LFG roles.

The core calls cannot run without a server, so these pin the shape of the live side; the decisions themselves are tested
standalone by forever/tools/test_lfg_fill_policy.cpp. Each assertion fails on the source before the change:
 1 the role memory is a slice-only host/TbHost*.cpp file with a core-free header
 2 ServerScript::OnPacketReceive feeds it real players' CMSG_SET_ROLE and Classic Group Finder role message
 3 both role messages are stored in the core's role-bit layout and resolve LFG -> party -> remembered -> spec -> dps
 4 the listing's RoleOfPlayer and the fill's MemberRole for other humans use that same fallback
 5 the fill's listing re-post keeps its role and the manual queue join path is unchanged
 6 a bot session keeps SMSG_ROLE_POLL_INFORM and the world tick answers it
 7 the answer runs the core's own set-role handler (Group::SetLfgRoles + hooks) with a pure role poll pick
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = ROOT / "forever/src"
ROLES_H = SRC / "host/TbHostLfgRoles.h"
ROLES_CPP = SRC / "host/TbHostLfgRoles.cpp"
GROUPFINDER = SRC / "host/TbHostGroupFinder.cpp"
FILL = SRC / "host/TbHostLfgFill.cpp"
PURE = SRC / "host/TbLfgFillPure.h"
SCRIPTS = SRC / "TbScripts.cpp"
SESSION_H = SRC / "TbBotSession.h"
SESSION_CPP = SRC / "TbBotSession.cpp"
CMAKE = ROOT / "CMakeLists.txt"


def read(path):
    return pathlib.Path(path).read_text()


def strip_comments(source):
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    return re.sub(r"//[^\n]*", "", source)


class Wiring(unittest.TestCase):
    def setUp(self):
        self.roles_h = read(ROLES_H)
        self.roles = read(ROLES_CPP)
        self.groupfinder = read(GROUPFINDER)
        self.fill = read(FILL)
        self.pure = read(PURE)
        self.scripts = read(SCRIPTS)
        self.session_h = read(SESSION_H)
        self.session_cpp = read(SESSION_CPP)
        self.cmake = read(CMAKE)

    def test_service_is_slice_only_and_header_is_core_free(self):
        # CMake adds host/TbHost*.cpp only in the TORTOISEBOTS_SLICE1 build.
        self.assertIn('EXCLUDE REGEX "/forever/src/(slice/[^/]*|host/TbHost[^/]*)\\\\.cpp$"', self.cmake)
        stripped = strip_comments(self.roles_h)
        for forbidden in ("Group.h", "Player.h", "WorldSession.h", "ObjectGuid.h", "Define.h", "WorldPacket.h"):
            self.assertNotIn(forbidden, stripped, forbidden)
        self.assertIn("void OnPacket(WorldSession* session, WorldPacket const& packet);", self.roles_h)

    def test_packet_hook_captures_both_role_messages(self):
        self.assertIn('#include "host/TbHostLfgRoles.h"', self.scripts)
        server = self.scripts[self.scripts.index("class tortoisebots_server"):self.scripts.index("class tortoisebots_commands")]
        self.assertIn("TortoiseBots::lfgroles::OnPacket(session, packet);", server)
        # Under the slice guard with the other host packet hooks: the off build has no host implementation.
        guard = server.index("#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1")
        self.assertLess(guard, server.index("TortoiseBots::lfgroles::OnPacket(session, packet);"))
        self.assertIn("case CMSG_SET_ROLE:", self.roles)
        self.assertIn("case CMSG_PERKS_PROGRAM_REQUEST_REFUND:", self.roles)
        self.assertIn("WorldPackets::Party::SetRole setRole(std::move(copy));", self.roles)
        self.assertIn("setRole.Read();", self.roles)
        self.assertIn("lfgfill::ValidCoreRoleBits(setRole.Role)", self.roles)
        self.assertIn("group->IsLeader(player->GetGUID()) || group->IsAssistant(player->GetGUID())", self.roles)
        # The two maps keep the core role bits and convert them with the pure layer mapping.
        self.assertIn("SoloRolesCore()", self.roles)
        self.assertIn("LfgRolesCore()", self.roles)
        self.assertIn("lfgfill::EngineRoleOfCore(itr->second)", self.roles)

    def test_role_resolution_order_is_shared(self):
        body = self.roles[self.roles.index("std::uint8_t RoleOf(Player* player, Group* group)"):]
        self.assertIn("lfgfill::RoleSources sources;", body)
        self.assertIn("sources.lfg = LfgRole(guid);", body)
        self.assertIn("sources.group = lfgfill::EngineRoleOfCore(group->GetLfgRoles(guid));", body)
        self.assertIn("sources.remembered = SoloRole(guid);", body)
        self.assertIn("sources.spec = groupfinder::RoleOfSpecializationRole(spec->Role);", body)
        self.assertIn("return lfgfill::ResolveRole(sources);", body)
        # Group Finder listing player and the fill's other humans both go through that one resolver.
        self.assertIn("return lfgroles::RoleOf(player, player->GetGroup());", self.groupfinder)
        self.assertIn("return lfgroles::RoleOfGuid(guid, group);", self.fill)
        self.assertIn("if (BotMgr::Instance().IsBot(guid))", self.fill)
        self.assertIn("h3::BotNaturalRoles(member)", self.fill)
        # The pure order: LFG/listing -> party -> remembered solo -> spec -> damage.
        pure = strip_comments(self.pure)
        self.assertIn("if (sources.lfg != RoleNone)", pure)
        self.assertIn("if (sources.group != RoleNone)", pure)
        self.assertIn("if (sources.remembered != RoleNone)", pure)
        self.assertIn("if (sources.spec != RoleNone)", pure)

    def test_listing_repost_and_queue_role_paths_stay(self):
        # A listing re-post still carries the role computed by RoleOfPlayer, and the queue join keeps its explicit role.
        self.assertIn("lfg::StartListingFill(player, activity->id, activity->name, RoleOfPlayer(player),", self.groupfinder)
        fill_body = self.fill[self.fill.index("ListingFill StartListingFill("):self.fill.index("void CancelListingFill(")]
        self.assertIn("entry.role = role;", fill_body)
        self.assertIn("JoinResult Join(Player* player, std::uint32_t dungeonId, std::uint8_t role)", self.fill)
        self.assertIn("JoinResult const joined = Join(sender, dungeonId, role);", self.fill)
        self.assertIn("JoinResult const joined = Join(who, dungeonId, role);", self.fill)

    def test_bot_session_captures_smsg_role_poll_inform(self):
        self.assertIn("bool HasRolePoll() const;", self.session_h)
        self.assertIn("bool TakeRolePoll(int8_t& partyIndex, ObjectGuid& from);", self.session_h)
        send = self.session_cpp[self.session_cpp.index("void BotSession::SendPacket("):self.session_cpp.index("void BotSession::CaptureCastResult(")]
        self.assertIn("SMSG_ROLE_POLL_INFORM", send)
        self.assertIn("CaptureRolePoll(*packet);", send)
        capture = self.session_cpp[self.session_cpp.index("void BotSession::CaptureRolePoll("):self.session_cpp.index("bool BotSession::HasRolePoll()")]
        self.assertIn("in.rpos(0);", capture)
        self.assertIn("in >> partyIndex >> from;", capture)
        self.assertIn("std::lock_guard<std::mutex> lock(_rolePollLock);", capture)
        self.assertIn("_rolePollPending = true;", capture)
        self.assertIn("_hasRolePoll.store(true, std::memory_order_relaxed);", capture)
        tick = self.session_cpp[self.session_cpp.index("bool BotSession::Tick(uint32 diff)"):]
        self.assertIn("TortoiseBots::lfgroles::AnswerRolePoll(player);", tick)
        self.assertIn("#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1", tick)
        self.assertLess(tick.index("if (_sawPlayer && !GetPlayer() && !PlayerLoading())"), tick.index("AnswerRolePoll(player)"))

    def test_role_poll_answer_uses_core_set_role_and_pure_pick(self):
        body = self.roles[self.roles.index("void AnswerRolePoll(Player* bot)"):]
        self.assertIn("session->TakeRolePoll(partyIndex, from)", body)
        self.assertIn("for (Group::MemberSlot const& slot : group->GetMemberSlots())", body)
        self.assertIn("BotMgr::Instance().IsBot(slot.guid)", body)
        self.assertIn("heldByHumans |= RoleOfGuid(slot.guid, group);", body)
        self.assertIn("GetPlayerLastingRole(bot->GetGUID())", body)
        self.assertIn("facts.naturalRoles = h3::BotNaturalRoles(bot);", body)
        self.assertIn("std::uint8_t const role = lfgfill::PickRoleForPoll(facts);", body)
        self.assertIn("WorldPackets::Party::SetRole setRole{ WorldPacket(CMSG_SET_ROLE) };", body)
        self.assertIn("setRole.PartyIndex = static_cast<std::uint8_t>(group->GetGroupCategory());", body)
        self.assertIn("setRole.TargetGUID = bot->GetGUID();", body)
        self.assertIn("lfgfill::CoreRoleBits(role) | (oldCoreBits & lfgfill::CoreRoleLeader)", body)
        self.assertIn("setRole.Role = coreBits;", body)
        self.assertIn("ws->HandleSetRoleOpcode(setRole);", body)
        self.assertIn("h3::QueueRekit(bot, code);", body)
        # The pick itself is pure and tested standalone.
        pure = strip_comments(self.pure)
        self.assertIn("PickRoleForPoll(RolePollFacts const& facts)", pure)
        self.assertIn("ClassFillsRole(facts.classId, role)", pure)
        self.assertIn("RoleTank || role == RoleHealer", pure)


if __name__ == "__main__":
    unittest.main()
