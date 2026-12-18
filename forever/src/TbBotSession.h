// A WorldSession without a client, for one bot character.
//
// Only PUBLIC WorldSession members are used: the core declares two friend classes for Karrz's own bot module, and this
// class is not one of them. That is on purpose (see docs/SPIKE.md, "private members").
#pragma once

#include "host/TbQuestShareOfferPure.h"

#include "ObjectGuid.h"
#include "WorldSession.h"

#include "host/TbReadyCheckPure.h"
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace TortoiseBots
{
// One asynchronous cast result the core sent to a bot's session, reduced to the few fields the engine needs. Copied
// out of the packet on whatever thread the core sent it from (a map update thread for most results) and handed to the
// engine on the world thread (SLICE2-R0-NOTES.md, "The cast-result queue").
struct CastResult
{
    enum class Kind : uint8_t
    {
        SpellFailure,   // SMSG_SPELL_FAILURE whose CasterUnit is the bot: the cast was cancelled (Spell::SendInterrupted)
        CastFailed,     // SMSG_CAST_FAILED: the core refused or aborted the bot's own cast (Spell::SendCastResult)
        SpellDelayed,   // SMSG_SPELL_DELAYED whose Caster is the bot: the core pushed its cast bar back (Spell::Delayed)
    };

    Kind kind = Kind::SpellFailure;
    ObjectGuid caster;      // the bot (SMSG_CAST_FAILED names no caster: it is the session's own character)
    ObjectGuid castId;      // the core's cast id, the key that pairs the two packets of one failure
    uint32 spellId = 0;
    uint32 reason = 0;      // the core's SpellCastResult (SMSG_SPELL_FAILURE: uint16 on the wire, SMSG_CAST_FAILED: int32)
    uint32 delayMs = 0;     // SpellDelayed only: the pushback the core reported (SMSG_SPELL_DELAYED ActualDelay)
    bool injected = false;  // `.tb castfail` / `.tb pushback`, not the core
};

// A ready check the core started in the bot's party, copied out of the SMSG_READY_CHECK_STARTED the bot's session was
// sent (Party::ReadyCheckStarted::Write, ForeverCore src/server/game/Server/Packets/PartyPackets.cpp:423-431). Bots
// have no client, so the session keeps the unanswered ones for the host's trigger poll; the engine's answer path is
// forever/src/host/TbReadyCheck.h. World thread only on the read side.
struct ReadyCheckStart
{
    int8_t partyIndex = 0;  // the group category the check runs in (0 the home party, 1 the instance party)
    ObjectGuid party;       // the party it runs in
    ObjectGuid initiator;   // the player who started it
    int64_t durationMs = 0; // how long the core gives the members to answer
};

// One failed buy or equip the core reported to this bot's session: SMSG_BUY_FAILED or SMSG_INVENTORY_CHANGE_FAILURE,
// reduced to the opcode and the core's result code. The engine's tell rows read it through their trigger poll
// (host/TbFeedback.h).
struct FailureNotice
{
    uint32_t opcode = 0;   // SMSG_BUY_FAILED (the core's BuyResult) or SMSG_INVENTORY_CHANGE_FAILURE (its InventoryResult)
    int32_t result = 0;    // the core's result code
};

// What `.tb where` prints for a bot.
struct CastResultCounts
{
    uint64_t queued = 0;         // accepted into the queue
    uint64_t delivered = 0;      // handed to the engine by DrainCastResults
    uint64_t dropped = 0;        // the queue was full: the oldest entry was removed to make room
    uint64_t refusedInTick = 0;  // SMSG_CAST_FAILED sent while this bot's own engine tick ran: the engine got that result as the return value of its own call, not queued
    uint64_t malformed = 0;      // a packet that did not read as the core writes it
    uint64_t delayed = 0;        // SpellDelayed results accepted into the queue (S2: the core pushed the bot's cast bar back)
    uint32_t pending = 0;        // queued, not delivered yet
};

class BotSession final : public WorldSession
{
public:
    BotSession(uint32 accountId, std::string accountName);
    ~BotSession() override = default;

    BotSession(BotSession const&) = delete;
    BotSession& operator=(BotSession const&) = delete;

    // Starts the asynchronous character load. False when a load is already running or the query set cannot be built.
    bool BeginLogin(ObjectGuid characterGuid);

    // One world tick. Returns false once the session is finished and can be dropped by the owner.
    bool Tick(uint32 diff);

    // Ask for a clean logout on the next Tick.
    void RequestLogout(std::string_view reason);

    // R10 (S3): the host's way to tell the engine about a teleport the session acknowledges for its Player. Called for a same-map teleport BEFORE
    // the session acknowledges it (the engine's PlayerbotAI::HandleTeleportAck acknowledges it itself, as on Turtle, then runs its landing logic while the
    // core still reports the teleport; the session acknowledges only what is still pending afterwards), and for a far teleport AFTER the session has
    // completed it (the Player is in the new world again).
    void SetTeleportAckHook(std::function<void()> hook) { _teleportAckHook = std::move(hook); }

    bool LoginPending() const { return _loginPending; }
    // A logout was asked for: the next Tick logs the Player out (BotMgr drops the engine brain before that).
    bool LogoutRequested() const { return _logoutRequested; }
    ObjectGuid GetCharacterGuid() const { return _characterGuid; }

    // Bots have no client: everything the server sends is dropped here, except (in a build with the engine, for a session
    // whose cast-result sink is on) the asynchronous cast results and pushbacks, which are copied into the queue below, and the
    // opcode of a quest-share offer (TakeQuestShareOffer). Called by the core from any thread that sends to this player, so
    // everything it touches is a mutex or an atomic.
    void SendPacket(WorldPacket const* packet, bool forced = false) override;

    // The cast-result queue (SMSG_SPELL_FAILURE of the bot's own casts, SMSG_CAST_FAILED, and SMSG_SPELL_DELAYED whose caster is the bot).
    // Bounded: CastResultCapacity entries; when full the OLDEST entry is removed and counted as dropped. Thread-safe. The engine is the only
    // consumer and drains it on the world thread (host/TbEngineBrain.cpp); nothing in this class calls the engine.
    static constexpr std::size_t CastResultCapacity = 32;
    void SetCastResultSink(bool on) { _castResultSink.store(on, std::memory_order_relaxed); }
    bool CastResultSink() const { return _castResultSink.load(std::memory_order_relaxed); }

    // Guild invites and petition offers are copied into the host's slot while this is on (an owned alt with
    // TortoiseBots.World.AltGuildAccept on). Any thread; no game action is taken on the sending thread. Turning it
    // off drops the bot's captured invite sender, so no tick reads a sender captured before the switch went off.
    void SetGuildOfferSink(bool on);
    bool GuildOfferSink() const { return _guildOfferSink.load(std::memory_order_relaxed); }
    // Petition offers for a bot that is not an owned alt (pool bots, free bots, hired companions): its charter answer
    // runs on the world tick. Any thread; no game action is taken on the sending thread.
    void SetCharterOfferSink(bool on) { _charterOfferSink.store(on, std::memory_order_relaxed); }
    bool CharterOfferSink() const { return _charterOfferSink.load(std::memory_order_relaxed); }

    // The summon flow's copies (host/TbHostSummonFlow.cpp): a summon request aimed at this bot (SMSG_SUMMON_REQUEST) and a party
    // invite (SMSG_PARTY_INVITE). A bot has no client to answer either, so the session keeps the latest of each for the world
    // thread; the answer goes through the core's own handlers. Any thread writes, the world thread takes and clears.
    void SetSummonSink(bool on) { _summonSink.store(on, std::memory_order_relaxed); }
    bool TakeSummonRequest(ObjectGuid& summoner);
    bool TakeGroupInvite();

    // The failure queue: a failed buy or equip the core reported for this bot, kept until the engine's tell trigger
    // takes it (host/TbFeedback.h). Bounded: FailureCapacity entries, the oldest dropped when full. Thread-safe; filled
    // in SendPacket on whatever thread the core sent from, taken on the world thread.
    static constexpr std::size_t FailureCapacity = 8;
    void SetFeedbackSink(bool on) { _feedbackSink.store(on, std::memory_order_relaxed); }
    bool FeedbackSink() const { return _feedbackSink.load(std::memory_order_relaxed); }
    // The cheap tick exit of every tell trigger: true while a failure waits, without taking the lock.
    bool HasFailure() const { return _hasFailure.load(std::memory_order_relaxed); }
    // Removes the oldest notice of this opcode (any result); false when none waits.
    bool TakeFailure(uint32_t opcode, FailureNotice& out);
    // Removes the oldest notice of this opcode and result; false when none waits.
    bool TakeFailure(uint32_t opcode, int32_t result, FailureNotice& out);
    // The engine's own refusal of a purchase it did not hand to the core (its budget gate): queued as the core's packet
    // would be, so the same tell row whispers it. World thread; inert when the sink is off.
    void NoteFailure(uint32_t opcode, int32_t result);

    void PushCastResult(CastResult const& result);                  // any thread
    std::size_t DrainCastResults(std::vector<CastResult>& out);     // appends the queued results in arrival order; counts them delivered
    std::size_t PeekCastResults(std::vector<CastResult>& out) const;  // appends a COPY of the queued results; the queue and the counts are untouched (`.tb castlog`)
    CastResultCounts GetCastResultCounts() const;                   // any thread
    // A failed cast of the bot's own spell (SMSG_SPELL_FAILURE or an asynchronous SMSG_CAST_FAILED) is also kept
    // beside the queue, which the engine's drain does not remove: a run task reads it to tell a cast the core broke
    // from one that completed. serials order the entries, so a reader ignores a failure from before its own cast.
    // Bounded like the queue (the oldest failed cast dropped); thread-safe.
    uint64_t CastFailureSerial() const;
    bool TakeSpellFailure(uint32_t spellId, uint64_t afterSerial, CastResult& out);
    // The latest SMSG_CAST_FAILED the core sent during this bot's own engine tick (see EngineTickScope): the answer to a core call
    // that returns nothing, such as Player::CastItemUseSpell. Returns false when there is none since the last take. World thread.
    bool TakeInTickRefusal(CastResult& out);
    // `.tb castfail`: builds the core's own typed packet (WorldPackets::Spells::SpellFailure for `interrupted`, CastFailed
    // otherwise) and sends it through Player::SendDirectMessage -> SendPacket, the path the core takes, so the reader and the
    // queue are exercised end to end. World thread. Empty string = sent, else why not.
    std::string InjectCastResult(uint32 spellId, uint32 reason, bool interrupted);
    // `.tb pushback`: builds the core's own typed packet (WorldPackets::Spells::SpellDelayed) for the bot's own cast and sends it through
    // Player::SendDirectMessage -> SendPacket, the path Spell::Delayed takes, so the reader and the queue are exercised end to end. World
    // thread. Empty string = sent, else why not.
    std::string InjectSpellDelay(uint32 delayMs);

    // The opcode of the last quest-share offer the core sent to this bot for `questId`, or 0 when the last offer was for another quest
    // or there was none. The core writes the same pending share record for a hand share (SMSG_QUEST_GIVER_QUEST_DETAILS with a sharing
    // player) and for the game's automatic party offer (SMSG_QUEST_CONFIRM_ACCEPT), and both are otherwise dropped: the answer needs
    // to know which one it was. Any thread (SendPacket) writes it; the world thread reads it.
    // The offer kind recorded for the core's pending share of `questId` by `sharer` (SMSG_QUEST_CONFIRM_ACCEPT for the
    // game's party confirm, SMSG_QUEST_GIVER_QUEST_DETAILS for a hand share, 0 when no record matches both), and clears the
    // record: one offer is consumed by one answer.
    uint32 TakeQuestShareOffer(uint32 questId, ObjectGuid const& sharer);

    // While one of these lives on the world thread, an SMSG_CAST_FAILED sent to `session` is a refusal of the engine's own
    // call (Spell::prepare answers synchronously and the engine reads the same result from its call): it is counted, not queued.
    class EngineTickScope
    {
    public:
        explicit EngineTickScope(BotSession const* session);
        ~EngineTickScope();
        EngineTickScope(EngineTickScope const&) = delete;
        EngineTickScope& operator=(EngineTickScope const&) = delete;
    private:
        BotSession const* _previous;
    };

    // The oldest ready check the core sent to this session that the engine has not taken yet, left in place; one per
    // group category is kept, so a home and an instance check both waiting for the bot's turn are both answered.
    // `serial` names this particular check. False when there is none. The packet arrives on whatever thread the core
    // broadcast it from; the peek runs on the world thread.
    bool PeekReadyCheckStart(ReadyCheckStart& out, uint64_t& serial) const;
    // The oldest start the engine holds for its deferred ready reply (the top-off is running), left in place. False
    // when there is none.
    bool PeekDeferredReadyCheckStart(ReadyCheckStart& out, uint64_t& serial) const;
    // Holds the start for the deferred reply: the poll stops raising it, and the reply answers it by serial. False when
    // the start is no longer held (answered, replaced by a newer check in the same category, or dropped with its party).
    bool DeferReadyCheckStart(uint64_t serial);
    // Removes the start with this serial once its answer has run; false when it is no longer held (answered, or a newer
    // check in the same category replaced it).
    bool ConsumeReadyCheckStart(uint64_t serial);
    // Retires the automatic answer waiting for the group category a manual order just voted in, so that queued event
    // cannot vote a second time; the other category's check keeps waiting. False when nothing was held for it.
    bool ConsumeReadyCheckCategory(uint8_t category);
    // The cheap tick exit: true while a start is waiting, without taking the lock.
    bool HasReadyCheckStart() const;

    // The last role poll (SMSG_ROLE_POLL_INFORM) the core broadcast to this bot's party, kept for the world tick
    // (host/TbHostLfgRoles.h). The packet may arrive on any sending thread; the take runs on the world thread.
    bool HasRolePoll() const;
    bool TakeRolePoll(int8_t& partyIndex, ObjectGuid& from);

private:
    void AcknowledgeTeleports();
    void CaptureCastResult(WorldPacket const& packet);
    void CaptureSpellDelay(WorldPacket const& packet);
    void CaptureQuestShareOffer(WorldPacket const& packet);
    void CaptureReadyCheckStart(WorldPacket const& packet);
    void CapturePartyUpdate(WorldPacket const& packet);
    void CaptureRolePoll(WorldPacket const& packet);
    void CaptureSummonRequest(WorldPacket const& packet);
    void CaptureFailure(WorldPacket const& packet);
    void PushFailure(FailureNotice const& notice);

    std::function<void()> _teleportAckHook;
    ObjectGuid _characterGuid;
    bool _loginPending = false;
    bool _logoutRequested = false;
    bool _sawPlayer = false;

    // The guild-offer sink: while on, SendPacket copies a guild invite / petition offer into the host's slot for this
    // bot. Any thread reads it; it is set on the world thread when the bot logs in or the config loads.
    std::atomic<bool> _guildOfferSink{ false };
    // The charter-offer sink: while on, SendPacket copies a petition offer into the host's slot for a bot that is not
    // an owned alt.
    std::atomic<bool> _charterOfferSink{ false };

    mutable std::mutex _readyCheckLock;                 // guards _readyCheckStarts; _hasReadyCheckStart mirrors it
    readycheck::PendingStarts<ReadyCheckStart> _readyCheckStarts;
    std::atomic<bool> _hasReadyCheckStart{ false };

    mutable std::mutex _rolePollLock;                   // guards the pending role poll; _hasRolePoll mirrors it
    int8_t _rolePollPartyIndex = 0;
    ObjectGuid _rolePollFrom;
    bool _rolePollPending = false;
    std::atomic<bool> _hasRolePoll{ false };

    std::atomic<bool> _castResultSink{ false };
    mutable std::mutex _castResultLock;                 // guards _castResults, _spellFailures and the counters below
    std::deque<CastResult> _castResults;
    CastResultCounts _castResultCounts;
    // The failed casts of the bot's own spells, in arrival order beside the queue (see TakeSpellFailure).
    struct SpellFailure
    {
        CastResult result;
        uint64_t serial = 0;
    };
    std::deque<SpellFailure> _spellFailures;
    uint64_t _spellFailureSerial = 0;
    CastResult _inTickRefusal;
    bool _hasInTickRefusal = false;

    std::atomic<bool> _feedbackSink{ false };
    mutable std::mutex _failureLock;                    // guards _failures; _hasFailure mirrors it
    std::deque<FailureNotice> _failures;
    std::atomic<bool> _hasFailure{ false };

    mutable std::mutex _questShareOfferLock;            // guards _questShareOffer
    tbhost::quest::share_packet::Captured _questShareOffer;

    // The summon flow's two captures (see TakeSummonRequest/TakeGroupInvite).
    std::atomic<bool> _summonSink{ false };
    mutable std::mutex _summonLock;                     // guards the two flags below
    ObjectGuid _summoner;
    bool _hasSummonRequest = false;
    bool _hasGroupInvite = false;
};
}
