#include "TbBotSession.h"
#include "host/TbHostAltGuild.h"
#include "host/TbHostLfgRoles.h"
#include "host/TbPerfGuard.h"
#include "host/TbQuestShareOfferPure.h"
#include "BattlenetAccountMgr.h"
#include "ByteBuffer.h"
#include "ClientBuildInfo.h"
#include "CombatLogPacketsCommon.h"
#include "DatabaseEnv.h"
#include "Group.h"
#include "Log.h"
#include "LoginQueryHolder.h"
#include "MapManager.h"
#include "MovementPackets.h"
#include "Opcodes.h"
#include "Player.h"
#include "WorldPacket.h"
#include "Spell.h"
#include "SpellPackets.h"
#include "WorldSocket.h"

#include <chrono>

namespace TortoiseBots
{
namespace
{
// The milliseconds one half of a far-teleport ack took (timing starts only when the slow-step key is on).
std::uint32_t ElapsedMs(std::chrono::steady_clock::time_point started)
{
    auto const ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    return ms > 0 ? static_cast<std::uint32_t>(ms) : 0;
}

// The bot session whose engine is being ticked on this thread (BotSession::EngineTickScope), or null.
thread_local BotSession const* t_tickingSession = nullptr;
// True while InjectCastResult sends its packet, so the queued entry is marked as injected.
thread_local bool t_injecting = false;
}

BotSession::EngineTickScope::EngineTickScope(BotSession const* session) : _previous(t_tickingSession)
{
    t_tickingSession = session;
}

BotSession::EngineTickScope::~EngineTickScope()
{
    t_tickingSession = _previous;
}

BotSession::BotSession(uint32 accountId, std::string accountName)
    : WorldSession(accountId, std::move(accountName), Battlenet::AccountMgr::GetIdByGameAccount(accountId), std::string(), std::shared_ptr<WorldSocket>(), SEC_PLAYER,
        EXPANSION_LEVEL_CURRENT, 0, std::string(), Minutes(0), 0, ClientBuild::VariantId{}, LOCALE_enUS, 0, false,
        /*isBot*/ true)
{
    // A normal session gets this from World::AddSession_. Bot sessions are not in the world's session map, so the
    // account-wide data (collections, account data, tutorials) is loaded here. The handshake packets it sends are dropped.
    InitializeSession();
}

bool BotSession::BeginLogin(ObjectGuid characterGuid)
{
    if (_loginPending || GetPlayer())
        return false;

    std::shared_ptr<LoginQueryHolder> holder = std::make_shared<LoginQueryHolder>(GetAccountId(), characterGuid);
    if (!holder->Initialize())
    {
        TC_LOG_ERROR("tortoisebots", "BotSession: login query set failed for {}", characterGuid.ToString());
        return false;
    }

    _characterGuid = characterGuid;
    _loginPending = true;

    // The same path a client login takes after CMSG_PLAYER_LOGIN: load, then WorldSession::HandlePlayerLogin puts the
    // Player in the world. The callback runs from WorldSession::Update (our Tick), on the world thread.
    AddQueryHolderCallback(CharacterDatabase.DelayQueryHolder(holder)).AfterComplete([this](SQLQueryHolderBase const& done)
    {
        _loginPending = false;
        HandlePlayerLogin(static_cast<LoginQueryHolder const&>(done));
        if (!GetPlayer())
        {
            TC_LOG_ERROR("tortoisebots", "BotSession: character {} did not load", _characterGuid.ToString());
            _logoutRequested = true;
        }
    });

    return true;
}

void BotSession::SetGuildOfferSink(bool on)
{
    _guildOfferSink.store(on, std::memory_order_relaxed);
    if (!on)
        tbhost::altguild::ForgetGuildInvite(_characterGuid);
}

void BotSession::SendPacket(WorldPacket const* packet, bool /*forced*/)
{
    // The guild offers are copied before the engine test, in both builds: a bot may have no brain yet (the login is
    // still loading) or run without the engine, and its offer must not be lost. Only the copy happens here; the
    // world tick decides and acts.
    if (packet)
    {
        bool const guildOffers = _guildOfferSink.load(std::memory_order_relaxed);
        bool const charterOffers = guildOffers || _charterOfferSink.load(std::memory_order_relaxed);
        if (guildOffers || charterOffers)
        {
            uint32 const opcode = packet->GetOpcode();
            if (guildOffers && opcode == SMSG_GUILD_INVITE)
                tbhost::altguild::NoteGuildInvite(_characterGuid, *packet);
            else if (charterOffers && opcode == SMSG_PETITION_SHOW_SIGNATURES)
                tbhost::altguild::NotePetitionOffer(_characterGuid, *packet);
        }
    }

    // A pending quest share's offer is not a cast result and is needed by a build without the engine too (the quest helpers are
    // compiled in both): record it before the slice-only cast capture below.
    if (packet && (packet->GetOpcode() == SMSG_QUEST_CONFIRM_ACCEPT || packet->GetOpcode() == SMSG_QUEST_GIVER_QUEST_DETAILS))
        CaptureQuestShareOffer(*packet);

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // Everything is dropped except the packets that tell the bot about its own cast bar, the ready check its party was
    // sent, the core ending its group membership, and (while an engine brain lives) its failed buys and equips. The
    // opcode test comes first and costs a few compares for every other packet; only a matching packet is copied and read.
    if (packet)
    {
        uint32 const opcode = packet->GetOpcode();
        if (_castResultSink.load(std::memory_order_relaxed))
        {
            if (opcode == SMSG_SPELL_DELAYED)
                CaptureSpellDelay(*packet);
            else if (opcode == SMSG_SPELL_FAILURE || opcode == SMSG_CAST_FAILED)
                CaptureCastResult(*packet);
        }
        if (opcode == SMSG_READY_CHECK_STARTED)
            CaptureReadyCheckStart(*packet);
        else if (opcode == SMSG_PARTY_UPDATE)
            CapturePartyUpdate(*packet);
        else if (opcode == SMSG_ROLE_POLL_INFORM)
            CaptureRolePoll(*packet);
        else if (_feedbackSink.load(std::memory_order_relaxed) &&
                 (opcode == SMSG_BUY_FAILED || opcode == SMSG_INVENTORY_CHANGE_FAILURE))
            CaptureFailure(*packet);
        if (_summonSink.load(std::memory_order_relaxed))
        {
            if (opcode == SMSG_SUMMON_REQUEST)
                CaptureSummonRequest(*packet);
            else if (opcode == SMSG_PARTY_INVITE)
            {
                std::lock_guard<std::mutex> lock(_summonLock);
                _hasGroupInvite = true;
            }
        }
    }
#else
    (void)packet;
#endif
}

void BotSession::CaptureReadyCheckStart(WorldPacket const& packet)
{
    // PartyPackets.cpp:423-431 writes PartyIndex (int8), PartyGUID, InitiatorGUID, then Duration, whose writer sends the
    // underlying int64 (PacketUtilities.h:340-344; the field is WorldPackets::Duration<Milliseconds> with the default
    // int64 underlying type). Read in that order; the party index is the group category the answer must name.
    ReadyCheckStart start;
    try
    {
        WorldPacket in(packet);
        in.rpos(0);
        in >> start.partyIndex >> start.party >> start.initiator >> start.durationMs;
    }
    catch (ByteBufferException const&)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(_readyCheckLock);
    _readyCheckStarts.Add(start);
    _hasReadyCheckStart.store(true, std::memory_order_relaxed);
}

void BotSession::CapturePartyUpdate(WorldPacket const& packet)
{
    // PartyUpdate::Write (ForeverCore src/server/game/Server/Packets/PartyPackets.cpp:584-590) writes uint16 PartyFlags,
    // uint8 PartyIndex, uint8 PartyType, int32 MyIndex, ObjectGuid PartyGUID, then the rest. Only the flags and the party
    // are read. GROUP_FLAG_DESTROYED is the core's own word that this player is no longer in that group: Group::RemoveMember
    // and Group::Disband send it through SendUpdateDestroyGroupToPlayer (Group.cpp:965-976, called at 699 and 790). A
    // ready-check start that party raised can never be answered once the bot has left it — the core does not replay a
    // check's start to a member who joins later — so the starts are dropped here, even if the bot rejoins the same
    // surviving group before the next poll.
    uint16 flags = 0;
    ObjectGuid party;
    try
    {
        WorldPacket in(packet);
        in.rpos(0);
        uint8 partyIndex = 0;
        uint8 partyType = 0;
        int32 myIndex = 0;
        in >> flags >> partyIndex >> partyType >> myIndex >> party;
    }
    catch (ByteBufferException const&)
    {
        return;
    }
    if (!(flags & GROUP_FLAG_DESTROYED))
        return;
    std::lock_guard<std::mutex> lock(_readyCheckLock);
    if (_readyCheckStarts.DropWhere([&party](ReadyCheckStart const& start) { return start.party == party; }))
        _hasReadyCheckStart.store(_readyCheckStarts.HasUnraised(), std::memory_order_relaxed);
}

// SMSG_SUMMON_REQUEST (WorldPackets::Movement::SummonRequest::Write, MovementPackets.cpp:1107): ObjectGuid SummonerGUID, then the
// realm address, area and reason, which the host does not read. The answer is Player::SummonIfPossible (host/TbHostSummonFlow.cpp),
// the same call the client's CMSG_SUMMON_RESPONSE reaches.
void BotSession::CaptureSummonRequest(WorldPacket const& packet)
{
    ObjectGuid summoner;
    try
    {
        WorldPacket in(packet);
        in.rpos(0);
        in >> summoner;
    }
    catch (ByteBufferException const&)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(_summonLock);
    _summoner = summoner;
    _hasSummonRequest = true;
}

// SMSG_ROLE_POLL_INFORM (WorldPackets::Party::RolePollInform::Write, PartyPackets.cpp:472-478): int8 PartyIndex,
// ObjectGuid From. The bot has no client; its answer runs on the world tick through the core's set-role handler.
void BotSession::CaptureRolePoll(WorldPacket const& packet)
{
    int8_t partyIndex = 0;
    ObjectGuid from;
    try
    {
        WorldPacket in(packet);
        in.rpos(0);
        in >> partyIndex >> from;
    }
    catch (ByteBufferException const&)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(_rolePollLock);
    _rolePollPartyIndex = partyIndex;
    _rolePollFrom = from;
    _rolePollPending = true;
    _hasRolePoll.store(true, std::memory_order_relaxed);
}

bool BotSession::HasRolePoll() const
{
    return _hasRolePoll.load(std::memory_order_relaxed);
}

bool BotSession::TakeRolePoll(int8_t& partyIndex, ObjectGuid& from)
{
    std::lock_guard<std::mutex> lock(_rolePollLock);
    if (!_rolePollPending)
        return false;
    partyIndex = _rolePollPartyIndex;
    from = _rolePollFrom;
    _rolePollPending = false;
    _hasRolePoll.store(false, std::memory_order_relaxed);
    return true;
}

bool BotSession::TakeSummonRequest(ObjectGuid& summoner)
{
    std::lock_guard<std::mutex> lock(_summonLock);
    if (!_hasSummonRequest)
        return false;
    summoner = _summoner;
    _summoner.Clear();
    _hasSummonRequest = false;
    return true;
}

bool BotSession::TakeGroupInvite()
{
    std::lock_guard<std::mutex> lock(_summonLock);
    bool const had = _hasGroupInvite;
    _hasGroupInvite = false;
    return had;
}

bool BotSession::PeekReadyCheckStart(ReadyCheckStart& out, uint64_t& serial) const
{
    std::lock_guard<std::mutex> lock(_readyCheckLock);
    return _readyCheckStarts.Peek(out, serial);
}

bool BotSession::PeekDeferredReadyCheckStart(ReadyCheckStart& out, uint64_t& serial) const
{
    std::lock_guard<std::mutex> lock(_readyCheckLock);
    return _readyCheckStarts.PeekDeferred(out, serial);
}

bool BotSession::DeferReadyCheckStart(uint64_t serial)
{
    std::lock_guard<std::mutex> lock(_readyCheckLock);
    bool const raised = _readyCheckStarts.MarkRaised(serial);
    if (raised)
        _hasReadyCheckStart.store(_readyCheckStarts.HasUnraised(), std::memory_order_relaxed);
    return raised;
}

bool BotSession::ConsumeReadyCheckStart(uint64_t serial)
{
    std::lock_guard<std::mutex> lock(_readyCheckLock);
    bool const dropped = _readyCheckStarts.Drop(serial);
    if (dropped)
        _hasReadyCheckStart.store(_readyCheckStarts.HasUnraised(), std::memory_order_relaxed);
    return dropped;
}

bool BotSession::ConsumeReadyCheckCategory(uint8_t category)
{
    std::lock_guard<std::mutex> lock(_readyCheckLock);
    bool const dropped = _readyCheckStarts.DropCategory(int8_t(category));
    if (dropped)
        _hasReadyCheckStart.store(_readyCheckStarts.HasUnraised(), std::memory_order_relaxed);
    return dropped;
}

bool BotSession::HasReadyCheckStart() const
{
    return _hasReadyCheckStart.load(std::memory_order_relaxed);
}

void BotSession::CaptureCastResult(WorldPacket const& packet)
{
    // The core's own readers read the fields back in the order the core's own Write wrote them (nothing is parsed by hand):
    //   SMSG_SPELL_FAILURE  WorldPackets::Spells::SpellFailure::Write (SpellPackets.cpp:532-542):
    //       ObjectGuid CasterUnit, ObjectGuid CastID, int32 SpellID, SpellCastVisual Visual, uint16 Reason, ObjectGuid FailedBy
    //   SMSG_CAST_FAILED    WorldPackets::Spells::CastFailed::Write (SpellPackets.cpp:555-565):
    //       ObjectGuid CastID, int32 SpellID, SpellCastVisual Visual, int32 Reason, int32 FailedArg1, int32 FailedArg2, ObjectGuid FailedBy
    // The fields after Reason are not read. The packet is copied first: reading moves the read position, and the same packet
    // object is also handed to the other receivers of a broadcast.
    CastResult result;
    try
    {
        WorldPacket in(packet);
        in.rpos(0);
        int32 spellId = 0;
        WorldPackets::Spells::SpellCastVisual visual;
        if (packet.GetOpcode() == SMSG_SPELL_FAILURE)
        {
            uint16 reason = 0;
            in >> result.caster >> result.castId >> spellId >> visual >> reason;
            // A broadcast of somebody else's failure that this bot "sees" is not this bot's cast.
            if (result.caster != _characterGuid)
                return;
            result.kind = CastResult::Kind::SpellFailure;
            result.reason = reason;
        }
        else
        {
            int32 reason = 0;
            in >> result.castId >> spellId >> visual >> reason;
            result.caster = _characterGuid;
            result.kind = CastResult::Kind::CastFailed;
            result.reason = uint32(reason);

            // The engine's own CastSpell call is refused synchronously (Spell::prepare sends the result and returns the same
            // code): the engine has it already, queueing it would make every refusal a second, "asynchronous" event.
            if (t_tickingSession == this)
            {
                result.spellId = uint32(spellId);
                std::lock_guard<std::mutex> lock(_castResultLock);
                ++_castResultCounts.refusedInTick;
                _inTickRefusal = result;    // kept for a helper whose core call returns nothing (Player::CastItemUseSpell, SLICE2-R0-NOTES.md U1)
                _hasInTickRefusal = true;
                return;
            }
        }
        result.spellId = uint32(spellId);
        result.injected = t_injecting;
    }
    catch (ByteBufferException const&)
    {
        std::lock_guard<std::mutex> lock(_castResultLock);
        ++_castResultCounts.malformed;
        return;
    }

    PushCastResult(result);
}

void BotSession::CaptureSpellDelay(WorldPacket const& packet)
{
    // WorldPackets::Spells::SpellDelayed::Write (SpellPackets.cpp:1128-1134): ObjectGuid Caster, uint32 ActualDelay. Spell::Delayed sends it
    // with SendMessageToSet(..., true), so it reaches the caster's own session too (Spell.cpp:8470-8474), and it is no failure: the cast goes
    // on, just later. The packet is copied first: reading moves the read position, and the same packet object is also handed to the set's
    // other receivers.
    CastResult result;
    try
    {
        WorldPacket in(packet);
        in.rpos(0);
        uint32 delayMs = 0;
        in >> result.caster >> delayMs;
        // A pushback of somebody else's cast that this bot "sees" is not this bot's bar.
        if (result.caster != _characterGuid)
            return;
        result.kind = CastResult::Kind::SpellDelayed;
        result.delayMs = delayMs;
        result.injected = t_injecting;
    }
    catch (ByteBufferException const&)
    {
        std::lock_guard<std::mutex> lock(_castResultLock);
        ++_castResultCounts.malformed;
        return;
    }

    PushCastResult(result);
}

// The two offers that leave a bot with a pending quest share. The core's own writers, in wire order:
//   SMSG_QUEST_CONFIRM_ACCEPT   QuestConfirmAcceptResponse::Write (QuestPackets.cpp:646-657): uint32 QuestID, ObjectGuid InitiatedBy, bit string
//   SMSG_QUEST_GIVER_QUEST_DETAILS QuestGiverQuestDetails::Write (QuestPackets.cpp:478-...): ObjectGuid QuestGiverGUID, ObjectGuid InformUnit,
//                               int32 QuestID, ...
// InformUnit is the player whose share the details page belongs to; a quest giver's own details page leaves it empty, so it is not a share.
void BotSession::CaptureQuestShareOffer(WorldPacket const& packet)
{
    namespace sp = tbhost::quest::share_packet;
    sp::ParsedOffer const parsed = sp::Parse(packet.GetOpcode() == SMSG_QUEST_GIVER_QUEST_DETAILS, packet.data(), packet.size());
    std::lock_guard<std::mutex> lock(_questShareOfferLock);
    _questShareOffer = sp::AfterPacket(_questShareOffer, parsed);
}

uint32 BotSession::TakeQuestShareOffer(uint32 questId, ObjectGuid const& sharer)
{
    namespace sp = tbhost::quest::share_packet;
    std::lock_guard<std::mutex> lock(_questShareOfferLock);
    sp::Offer const kind = sp::Match(_questShareOffer, questId, sharer.GetRawValue(0), sharer.GetRawValue(1));
    _questShareOffer = sp::Captured();   // consumed: the next share is judged on its own packet only
    if (kind == sp::Offer::PartyConfirm)
        return SMSG_QUEST_CONFIRM_ACCEPT;
    if (kind == sp::Offer::Manual)
        return SMSG_QUEST_GIVER_QUEST_DETAILS;
    return 0;
}

void BotSession::PushCastResult(CastResult const& result)
{
    std::lock_guard<std::mutex> lock(_castResultLock);
    if (result.kind == CastResult::Kind::SpellDelayed)
        ++_castResultCounts.delayed;
    if (_castResults.size() >= CastResultCapacity)
    {
        _castResults.pop_front();
        ++_castResultCounts.dropped;
    }
    _castResults.push_back(result);
    ++_castResultCounts.queued;
    // A failed cast of the bot's own spell is kept beside the queue too (TakeSpellFailure): the engine's drain
    // empties the queue, and the run task still has to see the failure that ended its item's cast.
    if (!result.injected && (result.kind == CastResult::Kind::SpellFailure || result.kind == CastResult::Kind::CastFailed))
    {
        if (_spellFailures.size() >= CastResultCapacity)
            _spellFailures.pop_front();
        _spellFailures.push_back(SpellFailure{ result, ++_spellFailureSerial });
    }
}

uint64_t BotSession::CastFailureSerial() const
{
    std::lock_guard<std::mutex> lock(_castResultLock);
    return _spellFailureSerial;
}

bool BotSession::TakeSpellFailure(uint32 spellId, uint64 afterSerial, CastResult& out)
{
    std::lock_guard<std::mutex> lock(_castResultLock);
    for (auto it = _spellFailures.begin(); it != _spellFailures.end(); ++it)
        if (it->result.spellId == spellId && it->serial > afterSerial)
        {
            out = it->result;
            _spellFailures.erase(it);
            return true;
        }
    return false;
}

std::string BotSession::InjectCastResult(uint32 spellId, uint32 reason, bool interrupted)
{
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    Player* player = GetPlayer();
    if (!player || !player->IsInWorld())
        return "the bot is not in the world";
    if (!CastResultSink())
        return "the cast-result queue is off (the bot has no running engine)";

    // A cast id the core would not produce (its counter starts at 1 per map), recognisable in a log.
    static std::atomic<uint32> counter{ 0x00F00000 };
    ObjectGuid const castId = ObjectGuid::Create<HighGuid::Cast>(SPELL_CAST_SOURCE_NORMAL, player->GetMapId(), spellId, counter.fetch_add(1));

    struct InjectingScope
    {
        InjectingScope() { t_injecting = true; }
        ~InjectingScope() { t_injecting = false; }
    } scope;

    if (interrupted)
    {
        WorldPackets::Spells::SpellFailure packet;
        packet.CasterUnit = _characterGuid;
        packet.CastID = castId;
        packet.SpellID = spellId;
        packet.Reason = uint16(reason);
        player->SendDirectMessage(packet.Write());
    }
    else
    {
        WorldPackets::Spells::CastFailed packet;
        packet.CastID = castId;
        packet.SpellID = int32(spellId);
        packet.Reason = int32(reason);
        player->SendDirectMessage(packet.Write());
    }
    return {};
#else
    (void)spellId; (void)reason; (void)interrupted;
    return "this build has no engine (TORTOISEBOTS_SLICE1 is off)";
#endif
}

std::string BotSession::InjectSpellDelay(uint32 delayMs)
{
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    Player* player = GetPlayer();
    if (!player || !player->IsInWorld())
        return "the bot is not in the world";
    if (!CastResultSink())
        return "the cast-result queue is off (the bot has no running engine)";

    struct InjectingScope
    {
        InjectingScope() { t_injecting = true; }
        ~InjectingScope() { t_injecting = false; }
    } scope;

    // The caster is the bot itself, as Spell::Delayed writes it.
    WorldPackets::Spells::SpellDelayed packet;
    packet.Caster = _characterGuid;
    packet.ActualDelay = int32(delayMs);
    player->SendDirectMessage(packet.Write());
    return {};
#else
    (void)delayMs;
    return "this build has no engine (TORTOISEBOTS_SLICE1 is off)";
#endif
}

bool BotSession::TakeInTickRefusal(CastResult& out)
{
    std::lock_guard<std::mutex> lock(_castResultLock);
    if (!_hasInTickRefusal)
        return false;
    out = _inTickRefusal;
    _hasInTickRefusal = false;
    return true;
}

std::size_t BotSession::DrainCastResults(std::vector<CastResult>& out)
{
    std::lock_guard<std::mutex> lock(_castResultLock);
    std::size_t const count = _castResults.size();
    out.insert(out.end(), _castResults.begin(), _castResults.end());
    _castResults.clear();
    _castResultCounts.delivered += count;
    return count;
}

std::size_t BotSession::PeekCastResults(std::vector<CastResult>& out) const
{
    std::lock_guard<std::mutex> lock(_castResultLock);
    out.insert(out.end(), _castResults.begin(), _castResults.end());
    return _castResults.size();
}

CastResultCounts BotSession::GetCastResultCounts() const
{
    std::lock_guard<std::mutex> lock(_castResultLock);
    CastResultCounts counts = _castResultCounts;
    counts.pending = uint32_t(_castResults.size());
    return counts;
}

void BotSession::CaptureFailure(WorldPacket const& packet)
{
    FailureNotice notice;
    notice.opcode = packet.GetOpcode();
    if (notice.opcode != SMSG_BUY_FAILED && notice.opcode != SMSG_INVENTORY_CHANGE_FAILURE)
        return;

    // The core's writers: BuyFailed::Write (ItemPackets.cpp) is VendorGUID, Muid, int32 Reason;
    // InventoryChangeFailure::Write is int32 BagResult first (ItemPackets.cpp). Only the result is kept.
    try
    {
        WorldPacket in(packet);
        in.rpos(0);
        if (notice.opcode == SMSG_BUY_FAILED)
        {
            ObjectGuid vendor;
            uint32 muid = 0;
            in >> vendor >> muid >> notice.result;
        }
        else
        {
            in >> notice.result;
        }
    }
    catch (ByteBufferException const&)
    {
        return;
    }
    PushFailure(notice);
}

void BotSession::PushFailure(FailureNotice const& notice)
{
    std::lock_guard<std::mutex> lock(_failureLock);
    if (_failures.size() >= FailureCapacity)
        _failures.pop_front();
    _failures.push_back(notice);
    _hasFailure.store(true, std::memory_order_relaxed);
}

bool BotSession::TakeFailure(uint32_t opcode, FailureNotice& out)
{
    std::lock_guard<std::mutex> lock(_failureLock);
    for (auto it = _failures.begin(); it != _failures.end(); ++it)
    {
        if (it->opcode != opcode)
            continue;
        out = *it;
        _failures.erase(it);
        _hasFailure.store(!_failures.empty(), std::memory_order_relaxed);
        return true;
    }
    return false;
}

bool BotSession::TakeFailure(uint32_t opcode, int32_t result, FailureNotice& out)
{
    std::lock_guard<std::mutex> lock(_failureLock);
    for (auto it = _failures.begin(); it != _failures.end(); ++it)
    {
        if (it->opcode != opcode || it->result != result)
            continue;
        out = *it;
        _failures.erase(it);
        _hasFailure.store(!_failures.empty(), std::memory_order_relaxed);
        return true;
    }
    return false;
}

void BotSession::NoteFailure(uint32_t opcode, int32_t result)
{
    if (!FeedbackSink())
        return;
    FailureNotice notice;
    notice.opcode = opcode;
    notice.result = result;
    PushFailure(notice);
}

void BotSession::RequestLogout(std::string_view reason)
{
    TC_LOG_INFO("tortoisebots", "BotSession: logout asked for {} ({})", _characterGuid.ToString(), reason);
    _logoutRequested = true;
}

void BotSession::AcknowledgeTeleports()
{
    Player* player = GetPlayer();
    if (!player)
        return;

    std::uint32_t const botGuidLow = player->GetGUID().GetCounter();
    switch (player->GetTeleportState())
    {
        case TeleportState::WaitingForTeleportAck:
        {
            perfguard::ScopedStep nearStep("teleport-near");
            // R10 (S3): the engine sees a same-map teleport BEFORE it is acknowledged (see SetTeleportAckHook): PlayerbotAI::HandleTeleportAck
            // acknowledges it itself, as on Turtle (AckNearTeleportCompat), and its landing logic reads IsBeingTeleportedNear(). Only a teleport still
            // pending afterwards (no engine, or the engine did not ack) is acknowledged here.
            if (_teleportAckHook)
            {
                _teleportAckHook();
                player = GetPlayer();
                if (!player || player->GetTeleportState() != TeleportState::WaitingForTeleportAck)
                    break;
            }
            // What the client answers to a teleport inside the map.
            WorldPackets::Movement::MoveTeleportAck ack{ WorldPacket(CMSG_MOVE_TELEPORT_ACK) };
            ack.MoverGUID = player->GetGUID();
            HandleMoveTeleportAck(ack);
            break;
        }
        case TeleportState::WaitingForSuspendTokenResponse:
        case TeleportState::WaitingForWorldPortAck:
            // Teleport to another map: the client would answer the suspend token and then the new-world packet.
            if (!player->IsInWorld())
            {
                // AiPlayerbot.FarTeleportAcksPerPass: a bot left waiting is still `IsBeingTeleported`, so its engine stays idle
                // until a later pass acknowledges it.
                if (!perfguard::MayAckFarTeleport(botGuidLow))
                    break;

                // The core creates the map (its grids, vmaps and mmaps) on the first arrival in it; the destination is
                // read before the ack, while the Player still holds it, and only when the slow-step key needs it.
                bool const timed = perfguard::SlowStepMs() > 0;
                std::uint32_t destMapId = 0;
                std::uint32_t destInstanceId = 0;
                bool created = false;
                if (timed)
                {
                    TeleportLocation const& dest = player->GetTeleportDest();
                    destMapId = dest.Location.GetMapId();
                    // Most dungeon entries name no instance: the core routes them on arrival, in CreateMap, through
                    // FindInstanceIdForPlayer (group instance, lock, BG, garrison). Probing instance 0 instead would call every
                    // such arrival a first one, including the 2nd-5th bot into an instance that already exists.
                    destInstanceId = dest.InstanceId ? *dest.InstanceId : sMapMgr->FindInstanceIdForPlayer(destMapId, player);
                    created = !sMapMgr->FindMap(destMapId, destInstanceId);
                }

                auto const worldportStart = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
                {
                    perfguard::ScopedStep worldportStep("worldport");
                    HandleMoveWorldportAck();
                    // Written before the scope ends: the dedicated line carries created=/instance= and the bot's
                    // rate limit; the scope's own line (if any) is then rate-limited.
                    if (timed)
                        perfguard::TeleportStep("worldport", destMapId, destInstanceId, created, ElapsedMs(worldportStart));
                }
                // R10 (S3): the engine hears of it once the Player is in the new world again (its bookkeeping and Reset() need a Player that is in the world;
                // the engine's own far-teleport branch, the ack itself, is already done above).
                if (_teleportAckHook)
                {
                    auto const hookStart = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
                    {
                        perfguard::ScopedStep hookStep("teleport-hook");
                        _teleportAckHook();
                    }
                    if (timed)
                        perfguard::TeleportStep("teleport-hook", destMapId, destInstanceId, created, ElapsedMs(hookStart));
                }
            }
            break;
        default:
            // Not waiting any more (the ack ran elsewhere, or the teleport ended): it must not hold an ack slot.
            perfguard::ForgetFarTeleportAck(botGuidLow);
            break;
    }
}

bool BotSession::Tick(uint32 diff)
{
    // A cold start spends its time here: the mark says login while this session has no Player yet.
    perfguard::Work(_loginPending || !GetPlayer() ? "login" : "session", "session", "tick");

    // A kick (a GM's `.kick`, a ban, the account owner taking the character over) is a forceExit in the core and was invisible to a
    // session without a socket; IsKickRequested() is the public read (WorldSession.h:1104). The reason is not kept, so the log line
    // names the request only. The kick poll normally wins: the core sets the kick flag at once, so this sees it first. The account-owner
    // case is the fallback: BotMgr::Update (ownerLoadingMs, 2 s) logs the bot out when the kick poll has not.
    if (IsKickRequested() && !_logoutRequested)
        RequestLogout("the core asked this session to leave (kick or ban)");

    // The base Update is safe without a socket: it reads no packets, runs the finished database callbacks (our login)
    // and the timed logout. It returns false for a session without a socket; that only means "drop me from the world's
    // session map", which a bot session is not in.
    WorldSessionFilter filter(this);
    WorldSession::Update(diff, filter);

    if (Player* player = GetPlayer())
    {
        _sawPlayer = true;

        // The core shows a player nothing (Player::CanNeverSee) until its client has reported its clock after the
        // loading screen (CMSG_MOVE_INIT_ACTIVE_MOVER_COMPLETE -> time sync). Without this a bot is in the world but
        // can see, and so attack or target, nothing. A bot has no client clock: the server's own time is its time.
        if (player->IsInWorld() && !player->HasPlayerLocalFlag(PLAYER_LOCAL_FLAG_OVERRIDE_TRANSPORT_SERVER_TIME))
        {
            player->SetPlayerLocalFlag(PLAYER_LOCAL_FLAG_OVERRIDE_TRANSPORT_SERVER_TIME);
            player->SetTransportServerTime(0);
            player->UpdateObjectVisibility(false);
        }
    }

    AcknowledgeTeleports();

    if (_logoutRequested && !_loginPending)
    {
        if (GetPlayer())
            LogoutPlayer(true);
        return false;
    }

    // The core logged the player out by itself (for example the owner logged in to this character).
    if (_sawPlayer && !GetPlayer() && !PlayerLoading())
        return false;

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    if (Player* player = GetPlayer(); player && player->IsInWorld() && !player->IsBeingTeleported() && HasRolePoll())
        TortoiseBots::lfgroles::AnswerRolePoll(player);
#endif

    return true;
}
}
