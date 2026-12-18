// The player role memory and the bots' answer to the party role poll (see host/TbHostLfgRoles.cpp).
//
// The core stores CMSG_SET_ROLE in the group, but for a solo player it only echoes RoleChangedInform; the role
// ticked in the Group Finder window (CMSG_PERKS_PROGRAM_REQUEST_REFUND) stays in an anonymous core map the module
// cannot read. This host keeps both per player, in the core's own role-bit layout, and resolves a human member's role
// in the order the fill expects: LFG/listing role, party role, remembered role, specialization, damage.
//
// A bot has no client to answer SMSG_ROLE_POLL_INFORM, so its session keeps the poll and the world tick answers it
// through the core's own CMSG_SET_ROLE handler (HandleSetRoleOpcode), which updates Group::SetLfgRoles, fires the
// listing update and the script hooks.
#pragma once

#include <cstdint>

class Group;
class ObjectGuid;
class Player;
class WorldPacket;
class WorldSession;

namespace TortoiseBots
{
namespace lfgroles
{
// ServerScript::OnPacketReceive (world thread, before the core's handler reads the packet): remembers the role a
// real player picked in the Group Finder window (CMSG_PERKS_PROGRAM_REQUEST_REFUND) or with CMSG_SET_ROLE
// (without a group the core discards it). The packet is only read.
void OnPacket(WorldSession* session, WorldPacket const& packet);

// Remembered engine role bits (RoleTank, RoleHealer, RoleDps or RoleNone) for one player, from the core role bits
// of each message. 0 when none was given.
std::uint8_t LfgRole(ObjectGuid const& guid);
std::uint8_t SoloRole(ObjectGuid const& guid);

// A human member's role: LFG/listing role, party role, remembered role, specialization, damage.
std::uint8_t RoleOf(Player* player, Group* group);
std::uint8_t RoleOfGuid(ObjectGuid const& guid, Group* group);

// World thread: take the role poll the bot's session captured and answer it as a client would. No-op without a
// pending poll, a party, or the bot as a member of that party.
void AnswerRolePoll(Player* bot);
} // namespace lfgroles
} // namespace TortoiseBots
