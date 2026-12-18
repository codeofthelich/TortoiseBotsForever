// The player role memory and the bots' answer to the party role poll, see host/TbHostLfgRoles.h.
#include "host/TbCoreGlue.h"
#include "host/TbHostLfgRoles.h"

#include "host/TbGroupFinderPure.h"
#include "host/TbLfgFillPure.h"
#include "host/TbOrdersApi.h"
#include "TbBotMgr.h"
#include "TbBotSession.h"

#include "ByteBuffer.h"
#include "DB2Stores.h"
#include "Group.h"
#include "ObjectAccessor.h"
#include "Optional.h"
#include "Opcodes.h"
#include "PartyPackets.h"
#include "Player.h"
#include "WorldPacket.h"
#include "WorldSession.h"
#include "runtime/PlayerbotAIStorage.h"

#include <map>

namespace TortoiseBots
{
namespace lfgroles
{
namespace
{
// Both maps store the core's role bits exactly as the client sent them (PLAYER_ROLE_TANK 0x02, HEALER 0x04,
// DAMAGE 0x08, LEADER 0x01); the role readers convert them to the engine's bits (0x01, 0x02, 0x04).
std::map<ObjectGuid, std::uint8_t>& LfgRolesCore()
{
    static std::map<ObjectGuid, std::uint8_t> roles;
    return roles;
}

std::map<ObjectGuid, std::uint8_t>& SoloRolesCore()
{
    static std::map<ObjectGuid, std::uint8_t> roles;
    return roles;
}

void Remember(std::map<ObjectGuid, std::uint8_t>& roles, ObjectGuid const& guid, std::uint8_t coreBits)
{
    if (coreBits == 0)
        roles.erase(guid);
    else
        roles[guid] = coreBits;
}

std::uint8_t EngineRoleOfMap(std::map<ObjectGuid, std::uint8_t> const& roles, ObjectGuid const& guid)
{
    auto const itr = roles.find(guid);
    return itr != roles.end() ? lfgfill::EngineRoleOfCore(itr->second) : lfgfill::RoleNone;
}

void RememberSetRole(Player* player, WorldPacket const& packet)
{
    try
    {
        WorldPacket copy(packet);
        if (copy.rpos() == 0 || copy.rpos() >= copy.size())
            return;
        WorldPackets::Party::SetRole setRole(std::move(copy));
        setRole.Read();
        if (!lfgfill::ValidCoreRoleBits(setRole.Role) || setRole.TargetGUID.IsEmpty())
            return;
        Group* group = player->GetGroup(setRole.PartyIndex);
        bool const self = setRole.TargetGUID == player->GetGUID();
        bool const allowed = self || (group && group->IsMember(setRole.TargetGUID) &&
            (group->IsLeader(player->GetGUID()) || group->IsAssistant(player->GetGUID())));
        if (!allowed)
            return;
        Remember(SoloRolesCore(), setRole.TargetGUID, setRole.Role);
    }
    catch (ByteBufferException const&)
    {
    }
}

void RememberLfgListRole(Player* player, WorldPacket const& packet)
{
    try
    {
        WorldPacket copy(packet);
        if (copy.rpos() == 0 || copy.rpos() >= copy.size())
            return;
        std::uint8_t mask = 0;
        copy >> mask;
        if (!lfgfill::ValidCoreRoleBits(mask))
            return;
        Remember(LfgRolesCore(), player->GetGUID(), mask);
    }
    catch (ByteBufferException const&)
    {
    }
}
} // namespace

void OnPacket(WorldSession* session, WorldPacket const& packet)
{
    if (!session || session->IsBot())
        return;
    Player* player = session->GetPlayer();
    if (!player || !player->IsInWorld())
        return;
    switch (packet.GetOpcode())
    {
        case CMSG_SET_ROLE:
            RememberSetRole(player, packet);
            break;
        case CMSG_PERKS_PROGRAM_REQUEST_REFUND:   // Classic: the roles ticked in the Group Finder window
            RememberLfgListRole(player, packet);
            break;
        default:
            break;
    }
}

std::uint8_t LfgRole(ObjectGuid const& guid)
{
    return EngineRoleOfMap(LfgRolesCore(), guid);
}

std::uint8_t SoloRole(ObjectGuid const& guid)
{
    return EngineRoleOfMap(SoloRolesCore(), guid);
}

std::uint8_t RoleOf(Player* player, Group* group)
{
    if (!player)
        return lfgfill::RoleDps;
    lfgfill::RoleSources sources;
    ObjectGuid const guid = player->GetGUID();
    sources.lfg = LfgRole(guid);
    if (group)
        sources.group = lfgfill::EngineRoleOfCore(group->GetLfgRoles(guid));
    sources.remembered = SoloRole(guid);
    if (ChrSpecializationEntry const* spec = player->GetPrimarySpecializationEntry())
        sources.spec = groupfinder::RoleOfSpecializationRole(spec->Role);
    return lfgfill::ResolveRole(sources);
}

std::uint8_t RoleOfGuid(ObjectGuid const& guid, Group* group)
{
    if (Player* player = ObjectAccessor::FindPlayer(guid))
        return RoleOf(player, group);
    lfgfill::RoleSources sources;
    sources.lfg = LfgRole(guid);
    if (group)
        sources.group = lfgfill::EngineRoleOfCore(group->GetLfgRoles(guid));
    sources.remembered = SoloRole(guid);
    return lfgfill::ResolveRole(sources);
}

void AnswerRolePoll(Player* bot)
{
    if (!bot || !bot->IsInWorld())
        return;
    BotSession* session = dynamic_cast<BotSession*>(bot->GetSession());
    if (!session || !session->HasRolePoll())
        return;

    std::int8_t partyIndex = 0;
    ObjectGuid from;
    if (!session->TakeRolePoll(partyIndex, from))
        return;

    Group* group = bot->GetGroup(Optional<uint8>(static_cast<uint8>(partyIndex)));
    if (!group || !group->IsMember(bot->GetGUID()))
        return;
    if (!from.IsEmpty() && !group->IsMember(from))
        return;

    std::uint8_t heldByHumans = 0;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        if (slot.guid == bot->GetGUID() || BotMgr::Instance().IsBot(slot.guid))
            continue;
        heldByHumans |= RoleOfGuid(slot.guid, group);
    }

    lfgfill::RolePollFacts facts;
    std::uint8_t const lasting = PlayerbotAIStorage::Instance().GetPlayerLastingRole(bot->GetGUID());
    if (lasting == lfgfill::RoleTank || lasting == lfgfill::RoleHealer || lasting == lfgfill::RoleDps)
        facts.forcedRole = lasting;
    facts.naturalRoles = h3::BotNaturalRoles(bot);
    facts.classId = unsigned(bot->GetClass());
    facts.heldByHumans = heldByHumans;
    std::uint8_t const role = lfgfill::PickRoleForPoll(facts);

    std::uint8_t const oldCoreBits = group->GetLfgRoles(bot->GetGUID());
    std::uint8_t const coreBits = lfgfill::CoreRoleBits(role) | (oldCoreBits & lfgfill::CoreRoleLeader);
    WorldPackets::Party::SetRole setRole{ WorldPacket(CMSG_SET_ROLE) };
    setRole.PartyIndex = static_cast<std::uint8_t>(group->GetGroupCategory());
    setRole.TargetGUID = bot->GetGUID();
    setRole.Role = coreBits;
    if (WorldSession* ws = bot->GetSession())
        ws->HandleSetRoleOpcode(setRole);
    if (oldCoreBits != coreBits)
    {
        std::string code;
        h3::QueueRekit(bot, code);
    }
    sLog.outString("TortoiseBots: LFG roles: %s answered the role poll as %s", bot->GetName().c_str(), lfgfill::RoleName(role));
}
} // namespace lfgroles
} // namespace TortoiseBots
