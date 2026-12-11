// The summon flow (see host/TbHostSummonFlow.h for what it answers and why it is host-driven).

#include "host/TbCoreGlue.h"
#include "host/TbHostSummonFlow.h"
#include "host/TbH3.h"
#include "host/TbH4.h"
#include "TbBotMgr.h"
#include "TbBotSession.h"

#include "behavior/PlayerConvenience.h"
#include "behavior/SummonConditionPolicy.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/PlayerbotSecurity.h"
#include "playerbot/PlayerbotTextMgr.h"
#include "playerbot/WorldPosition.h"
#include "runtime/HireLifecycle.h"
#include "runtime/PlayerbotAIStorage.h"

#include "CellImpl.h"
#include "GameObject.h"
#include "GridNotifiers.h"
#include "Group.h"
#include "Log.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "Opcodes.h"
#include "PartyPackets.h"
#include "Player.h"
#include "SharedDefines.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Unit.h"
#include "WorldPacket.h"
#include "WorldSession.h"

#include <deque>
#include <list>
#include <mutex>
#include <string>
#include <vector>

namespace tbhost
{
namespace summon
{
namespace
{
// One click on a summoning object, copied off the packet thread. Nothing is resolved yet.
struct Click
{
    ObjectGuid player;
    ObjectGuid go;
};

// Bounded: a player does not click hundreds of objects between two world ticks; the excess is dropped rather than queued forever.
constexpr std::size_t kClickCapacity = 64;

std::mutex& ClickLock()
{
    static std::mutex lock;
    return lock;
}

std::deque<Click>& Clicks()
{
    static std::deque<Click> clicks;
    return clicks;
}

constexpr std::uint32_t kClickTickMs = 1000;
std::uint32_t& ElapsedMs()
{
    static std::uint32_t elapsed = 0;
    return elapsed;
}

TortoiseBots::BotSession* BotSessionOf(Player* bot)
{
    WorldSession* session = bot ? bot->GetSession() : nullptr;
    return session && session->IsBot() ? dynamic_cast<TortoiseBots::BotSession*>(session) : nullptr;
}

void Tell(Player* bot, Player* player, std::string const& text)
{
    if (text.empty())
        return;
    if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot))
        ai->TellPlayerNoFacing(player, text);
}

// ---- a party invite aimed at a bot ----

// The core's own answer to CMSG_PARTY_INVITE_RESPONSE: accept (Group::AddMember and the party packets) or decline
// (Player::UninviteFromGroup plus SMSG_GROUP_DECLINE to the leader). The bot's invite is the live state the core set when the
// inviter's client invited it (HandlePartyInviteOpcode), so nothing is parsed out of the packet: the two fields the handler reads
// are set directly (bits in a client's body, which there is no client here to write).
void AnswerInvite(Player* bot, bool accept, Group* invite)
{
    WorldPackets::Party::PartyInviteResponse response{ WorldPacket(CMSG_PARTY_INVITE_RESPONSE) };
    response.Accept = accept;
    response.PartyIndex = static_cast<uint8>(invite->GetGroupCategory());
    bot->GetSession()->HandlePartyInviteResponseOpcode(response);
}

// The donor's summon-on-group-accept: only the inviter's own bot is summoned (an owned bot or an active hire), only from the same
// map, and only beyond sight range - a near invite needs no summon. The condition dials are read once here.
void SummonOnAccept(Player* inviter, Player* bot)
{
    bool const eligible = TortoiseBots::BotMgr::Instance().IsOwnedBot(bot->GetGUID()) ||
        TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID());
    if (!eligible || !sPlayerbotAIConfig.ownedBotSummonWhenGroup)
        return;
    if (bot->GetMapId() != inviter->GetMapId() || bot->GetDistance(inviter) <= sPlayerbotAIConfig.sightDistance)
        return;

    TortoiseBots::SummonConditions conditions;
    conditions.allowInCombat = sPlayerbotAIConfig.ownedBotSummonAllowInCombat;
    conditions.allowMasterDead = sPlayerbotAIConfig.ownedBotSummonAllowMasterDead;
    conditions.allowBotDead = sPlayerbotAIConfig.ownedBotSummonAllowBotDead;
    conditions.revive = sPlayerbotAIConfig.ownedBotSummonRevive;
    conditions.repair = sPlayerbotAIConfig.ownedBotSummonRepair;
    conditions.cooldown = sPlayerbotAIConfig.ownedBotSummonCooldown;
    TortoiseBots::PlayerConvenience::SummonOutcome const outcome =
        TortoiseBots::PlayerConvenience::Instance().RequestGroupSummon(inviter, bot, conditions);
    if (!outcome.started)
        TC_LOG_DEBUG("tortoisebots", "summon-on-accept for bot {} refused ({})", bot->GetName(), outcome.code);
}

void TakeInvite(Player* bot)
{
    Group* invite = bot->GetGroupInvite();
    if (!invite)
        return;

    Player* inviter = ObjectAccessor::FindPlayer(invite->GetLeaderGUID());
    bool const who = inviter && inviter->IsInWorld() && inviter != bot;
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!who || !ai)
    {
        if (who)
            AnswerInvite(bot, false, invite);
        return;
    }

    // The engine's own rule for who may command this bot (whisper commands use the same level): an owner, a guild bot's officers, a
    // GameMaster, or another player once the group is open to them.
    if (!ai->GetSecurity()->CheckLevelFor(PlayerbotSecurityLevel::PLAYERBOT_SECURITY_INVITE, true, inviter))
    {
        TC_LOG_DEBUG("tortoisebots", "bot {} declines the party invite of {}", bot->GetName(), inviter->GetName());
        AnswerInvite(bot, false, invite);
        return;
    }
    // A pool bot takes another pool bot's invite only when the pool groups itself (AiPlayerbot.RandomBotGroupNearby).
    if (!sPlayerbotAIConfig.randomBotGroupNearby && TortoiseBots::BotMgr::Instance().IsFreePoolBot(bot->GetGUID()) &&
        TortoiseBots::BotMgr::Instance().IsFreePoolBot(inviter->GetGUID()))
    {
        AnswerInvite(bot, false, invite);
        return;
    }

    AnswerInvite(bot, true, invite);

    // The core adds the member in the handler; a refusal (a full group, a race with a disband) leaves no membership.
    if (!bot->GetGroup() || !bot->GetGroup()->IsMember(inviter->GetGUID()))
        return;

    // The inviter is the bot's master from here on, as `.tb group`/`.bot invite` make one. A free bot's host bind already takes
    // the engine through the full adoption (BotMgr::BindMaster); any other bot keeps its old engine master through a host re-bind,
    // so the engine is taken through the same adoption here: master pointer, full reset, the commanded kit and follow.
    bool const wasFree = TortoiseBots::BotMgr::Instance().IsFreeBot(bot->GetGUID());
    TortoiseBots::BotMgr::Instance().SetMaster(bot->GetGUID(), inviter->GetGUID());
    if (!wasFree)
    {
        ai->SetMaster(inviter);
        ai->Reset(true);
        ai->StopMoving();
        ai->ResetStrategies();
        ai->SetMovementStrategy("follow");
    }
    SummonOnAccept(inviter, bot);
}

// ---- a summon request aimed at a bot ----

void TakeSummonRequest(Player* bot, ObjectGuid summoner)
{
    // The client handler's own gate (WorldSession::HandleSummonResponseOpcode, MovementHandler.cpp:821): a dead or fighting player
    // does not answer. A bot that cannot come declines at once instead of leaving the caster's portal waiting for the timeout.
    if (!bot->HasSummonPending())
        return;
    bool const answer = bot->IsAlive() && !bot->IsInCombat();
    if (!answer)
        TC_LOG_DEBUG("tortoisebots", "bot {} declines the summon of {} (dead or in combat)", bot->GetName(), summoner);
    // Player::SummonIfPossible: the accept teleports the bot to the summon point the core recorded, the way the client's
    // CMSG_SUMMON_RESPONSE does. A cross-map landing unsummons a live pet and the landing ack resummons it beside the bot.
    bot->SummonIfPossible(answer);
}

// ---- a player's use of a summoning object ----

bool MeetingStoneNear(Player* who, float range)
{
    std::list<GameObject*> targets;
    Trinity::AllGameObjectsWithEntryInRange check(who, 0, range);
    Trinity::GameObjectListSearcher<Trinity::AllGameObjectsWithEntryInRange> searcher(who, targets, check);
    Cell::VisitAllObjects(who, searcher, range);
    for (GameObject* go : targets)
        if (go && go->isSpawned() && go->GetGoType() == GAMEOBJECT_TYPE_MEETINGSTONE)
            return true;
    return false;
}

bool InnkeeperNear(Player* who, float range)
{
    std::list<Unit*> targets;
    Trinity::AnyUnitInObjectRangeCheck check(who, range);
    Trinity::UnitListSearcher<Trinity::AnyUnitInObjectRangeCheck> searcher(who, targets, check);
    Cell::VisitAllObjects(who, searcher, range);
    for (Unit* unit : targets)
        if (unit && unit->ToCreature() && unit->IsInnkeeper())
            return true;
    return false;
}

enum class Hearth : uint8
{
    Ready,
    NoStone,
    OnCooldown
};

// The innkeeper route spends the moving character's hearthstone (item 6948, spell 8690), as the donor does: the trip costs one
// hearthstone cooldown and nothing when the stone is missing or already cooling down.
Hearth CheckHearthstone(Player* who)
{
    if (!who->HasItemCount(6948, 1, false))
        return Hearth::NoStone;
    SpellInfo const* info = sSpellMgr->GetSpellInfo(8690, DIFFICULTY_NORMAL);
    if (!info || who->GetSpellHistory()->HasCooldown(info))
        return Hearth::OnCooldown;
    return Hearth::Ready;
}

void SpendHearthstone(Player* who)
{
    if (SpellInfo const* info = sSpellMgr->GetSpellInfo(8690, DIFFICULTY_NORMAL))
        who->GetSpellHistory()->StartCooldown(info, 0);
}

// The bot to the player, through the one summon service (safe beside-spot, pet hand-over, follow restore on arrival).
bool BringBotTo(Player* bot, Player* player)
{
    TortoiseBots::PlayerConvenience::SummonOutcome const outcome =
        TortoiseBots::PlayerConvenience::Instance().RequestSummon(player, bot);
    if (outcome.started)
        return true;
    Tell(bot, player, outcome.text.empty() ? std::string("Not enough place to summon") : outcome.text);
    return false;
}

// The player to the bot: the donor's "a bot at a meeting stone summons you" route. A real player keeps the core's own pet rule
// (the teleport does not hand a player's pet over), and the player is not stopped by its own combat: it asked.
bool BringPlayerTo(Player* player, Player* bot)
{
    TortoiseBots::h3::Rec rec("summon");
    rec.S("bot", bot->GetName()).S("to", player->GetName());
    TortoiseBots::h4::TeleportResult const tele =
        TortoiseBots::h4::TeleportBotNextTo(player, bot, false, rec, nullptr, true, false, false);
    if (tele.started)
        return true;
    Tell(bot, player, tele.text.empty() ? std::string("Not enough place to summon") : tele.text);
    return false;
}

// The donor UseMeetingStoneAction route, for one bot of the clicking player: the free summon (a GameMaster or
// AiPlayerbot.NonGmFreeSummon), the short-range island teleport, then the meeting-stone and innkeeper routes in both directions.
void SummonRoute(Player* player, Player* bot)
{
    if (bot == player || !bot->IsInWorld() || bot->IsBeingTeleported())
        return;
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai)
        return;
    if (bot->IsInCombat())
    {
        Tell(bot, player, "I am in combat");
        return;
    }

    bool const gameMaster = player->GetSession() && player->GetSession()->GetSecurity() > SEC_PLAYER;
    if (gameMaster || sPlayerbotAIConfig.nonGmFreeSummon)
    {
        if (BringBotTo(bot, player))
            Tell(bot, player, BOT_TEXT("hello"));
        return;
    }

    // Same map, no path to the player (an island or a floor the navmesh cannot leave) and inside sight: the short teleport.
    if (bot->GetMapId() == player->GetMapId() && !WorldPosition(bot).canPathTo(WorldPosition(player), bot) &&
        bot->GetDistance(player) < sPlayerbotAIConfig.sightDistance)
    {
        BringBotTo(bot, player);
        return;
    }

    if (bot->IsInFlight())
        return;

    float const sight = sPlayerbotAIConfig.sightDistance;

    // A meeting stone stands with the player: the bot comes to it. A route that cannot land (no spot) falls through to the next.
    if (MeetingStoneNear(player, sight) && BringBotTo(bot, player))
    {
        Tell(bot, player, BOT_TEXT("hello"));
        return;
    }

    // An innkeeper stands with the player and the bot carries a ready hearthstone: the bot comes, at the price of its hearthstone.
    if (sPlayerbotAIConfig.summonAtInnkeepersEnabled && InnkeeperNear(player, sight))
    {
        switch (CheckHearthstone(bot))
        {
            case Hearth::NoStone:   Tell(bot, player, "I have no hearthstone"); break;
            case Hearth::OnCooldown: Tell(bot, player, "My hearthstone is not ready"); break;
            case Hearth::Ready:
                SpendHearthstone(bot);
                if (BringBotTo(bot, player))
                {
                    Tell(bot, player, BOT_TEXT("hello"));
                    return;
                }
                break;
        }
    }

    // The bot stands at a meeting stone: the player is brought to it.
    if (MeetingStoneNear(bot, sight) && BringPlayerTo(player, bot))
    {
        Tell(bot, player, "Welcome!");
        return;
    }

    // The bot stands at an innkeeper and the player carries a ready hearthstone: the player is brought, at the price of its own.
    if (sPlayerbotAIConfig.summonAtInnkeepersEnabled && InnkeeperNear(bot, sight))
    {
        switch (CheckHearthstone(player))
        {
            case Hearth::NoStone:   Tell(bot, player, "You have no hearthstone"); break;
            case Hearth::OnCooldown: Tell(bot, player, "Your hearthstone is not ready"); break;
            case Hearth::Ready:
                SpendHearthstone(player);
                if (BringPlayerTo(player, bot))
                {
                    Tell(bot, player, "Welcome!");
                    return;
                }
                break;
        }
    }

    Tell(bot, player, "Not enough place to summon");
}

void ApplyClick(Click const& click)
{
    Player* player = ObjectAccessor::FindPlayer(click.player);
    if (!player || !player->IsInWorld() || player->IsBeingTeleported() || player->IsInFlight())
        return;
    Map* map = player->GetMap();
    if (!map)
        return;
    GameObject* go = map->GetGameObject(click.go);
    if (!go || !go->GetGOInfo())
        return;
    GameobjectTypes const type = go->GetGoType();
    if (type != GAMEOBJECT_TYPE_RITUAL && type != GAMEOBJECT_TYPE_MEETINGSTONE)
        return;

    // The donor's addressee rule: the selected character, or (nothing selected) the bots of the player's own party.
    ObjectGuid const selected = player->GetTarget();
    bool const hasSelection = !selected.IsEmpty();
    std::vector<Player*> bots = TortoiseBots::BotMgr::Instance().BotsOfMaster(player->GetGUID());
    for (Player* bot : bots)
    {
        if (hasSelection && selected != bot->GetGUID())
            continue;
        if (!hasSelection && bot->GetGroup() != player->GetGroup())
            continue;
        SummonRoute(player, bot);
    }
}
} // namespace

void OnPacket(WorldSession* session, WorldPacket& packet)
{
    if (!session || packet.GetOpcode() != CMSG_GAME_OBJ_USE)
        return;
    Player* player = session->GetPlayer();
    if (!player)
        return;
    ObjectGuid object;
    try
    {
        WorldPacket copy(packet);   // the hook runs before the core's handler reads it
        copy >> object;
    }
    catch (ByteBufferException const&)
    {
        return;
    }
    if (object.IsEmpty())
        return;
    std::lock_guard<std::mutex> guard(ClickLock());
    if (Clicks().size() >= kClickCapacity)
        Clicks().pop_front();
    Clicks().push_back(Click{ player->GetGUID(), object });
}

void Tick(std::uint32_t diffMs)
{
    // The arrivals run every world tick: the timeout and the follow restore are read in milliseconds.
    TortoiseBots::PlayerConvenience::Instance().Update(diffMs);

    ElapsedMs() += diffMs;
    if (ElapsedMs() < kClickTickMs)
        return;
    ElapsedMs() = 0;

    std::deque<Click> clicks;
    {
        std::lock_guard<std::mutex> guard(ClickLock());
        clicks.swap(Clicks());
    }
    for (Click const& click : clicks)
        ApplyClick(click);
}

void TickBot(Player* bot)
{
    TortoiseBots::BotSession* session = BotSessionOf(bot);
    if (!session || !bot->IsInWorld() || bot->IsBeingTeleported())
        return;

    ObjectGuid summoner;
    if (session->TakeSummonRequest(summoner))
        TakeSummonRequest(bot, summoner);
    // A bot without a brain (the spike build, or a brain that failed to build) cannot follow an inviter: its invite is left pending
    // rather than accepted into a party the bot does not play in.
    if (PlayerbotAIStorage::Instance().GetAI(bot) && session->TakeGroupInvite())
        TakeInvite(bot);
}
}
}
