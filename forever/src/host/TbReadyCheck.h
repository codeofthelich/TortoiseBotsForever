// The ready check on ForeverCore: the bot answers the core's ready check (the party UI's "Are you ready?") and
// reports its readiness, and `.bot action ready` / the addon's ready button run the same engine action.
//
// The shapes, and where they come from:
//   * incoming: the core broadcasts SMSG_READY_CHECK_STARTED to every member's session (Group::StartReadyCheck,
//     ForeverCore src/server/game/Groups/Group.cpp:1507-1529); a bot's session has no socket, so TbBotSession.cpp keeps
//     the unanswered ones and the engine's "ready check" trigger takes them through Poll below.
//   * answer: CMSG_READY_CHECK_RESPONSE as the core's reader expects it (ReadyCheckResponseClient::Read,
//     src/server/game/Server/Packets/PartyPackets.cpp:433-439) into WorldSession::HandleReadyCheckResponseOpcode
//     (GroupHandler.cpp:614-622), the call a client's packet ends in.
//   * the readiness rule: TB's ReadyCheckAction checkers with TB's thresholds (host/TbReadyCheckPure.h).
//
// Core only: no legacy type is named here, so both builds include it. The engine-facing half of Run is behind
// TORTOISEBOTS_SLICE1 in TbReadyCheck.cpp.
#pragma once

#include <string>

#include "Group.h"
#include "Optional.h"
#include "Player.h"

#include "host/TbReadyCheckPure.h"

namespace TortoiseBots
{
namespace readycheck
{
// The group a check runs in: the session's party index names the group category (Player::GetGroup(Optional<uint8>),
// ForeverCore src/server/game/Entities/Player/Player.cpp:26950-26966); -1 is the bot's own party, which a manual
// `.bot action ready` uses.
inline Group* GroupOf(Player* bot, int8 partyIndex)
{
    if (!bot)
        return nullptr;
    return partyIndex < 0 ? bot->GetGroup() : bot->GetGroup(Optional<uint8>(uint8(partyIndex)));
}

// What one answer did.
struct Outcome
{
    bool reported = false;   // the readiness line was whispered to the requester
    bool answered = false;   // the core's ready check running in the bot's party got the bot's response
    bool ready = false;
    uint32_t failed = 0;     // CheckFlag bits of the failed checks (0 when ready)
    std::string reason;      // ReasonOf(failed): empty when ready
};

// Which check an answer belongs to. An incoming core check names the group the core sent it for, the player who
// started it and the pending start the poll raised it from, so the answer is refused unless the bot is still in that
// party and that exact start is still waiting (the session drops a start when the core ends the bot's membership in
// its group, so a start cannot answer a check the bot missed while it was away); a manual order (`.bot action ready`,
// the addon) answers the bot's own party, names nothing, and retires the automatic answer waiting for that same check.
struct Check
{
    int8 partyIndex = -1;    // the check's group category (-1: the bot's own party)
    ObjectGuid party;        // the party the check was sent for; empty for a manual order
    ObjectGuid initiator;    // the player who started it; empty for a manual order
    uint64_t serial = 0;     // the session's pending start (PendingStarts::Serial); 0 for a manual order
};

// The requester half of the facts: who the answer is for, on which map, how far. A manual order names the player who
// gave it; an incoming check its initiator.
inline void FillRequester(Facts& facts, Player* bot, Player* requester)
{
    facts.requesterKnown = requester && requester->IsInWorld();
    facts.requesterSameMap = facts.requesterKnown && bot->IsInMap(requester);
    facts.requesterYards = facts.requesterKnown ? bot->GetDistance2d(requester) : 0.0f;
}

// Whispers TB's readiness line to the requester (the same line and colours Answer sends). False when there was nobody to
// tell: no requester, the bot itself, or a bot requester with no socket. World thread.
bool Report(Player* bot, Player* requester, Facts const& facts);

// Holds an incoming check's confirm for the top-off: the session marks the start as handed to the engine, so the poll
// stops raising that check, and keeps it for Reply to answer. False when the start is no longer held (answered or
// replaced in the meantime). World thread.
bool Defer(Player* bot, Check const& check);

// The bot answers now: judges its readiness, whispers TB's report line to the requester (the player who started the
// check, or the player who gave a manual order) and sends the response into the ready check running in its party. An
// incoming check is answered only in the party and run it was sent for, and only once (its session start is consumed
// here); a stale event whose check ended, was replaced or whose party the bot left is dropped with nothing reported
// and nothing answered. With no check running the report still goes out and `answered` stays false (the core drops a
// response to no check). `report` false answers without a second readiness line (the deferred confirm's reply already
// reported when it took the check). World thread.
Outcome Answer(Player* bot, Player* requester, Facts const& facts, Limits const& limits, Check const& check,
    bool report);

// The deferred confirm's reply: answers every check the session holds for this bot (one per group category), each judged
// from its own initiator, without reporting readiness again. A held start whose check already ended is dropped, not
// answered. World thread.
Outcome Reply(Player* bot, Facts const& facts, Limits const& limits);

// `.bot action ready` and the addon's button: the engine's own "ready check" action on this bot, the same action the
// incoming check fires, through PlayerbotAI::DoSpecificAction. False with a code and a detail when the bot cannot try
// (no brain, the engine not built in). World thread.
bool Run(Player* bot, Player* requester, std::string& code, std::string& detail);
} // namespace readycheck
} // namespace TortoiseBots

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
#include "ObjectAccessor.h"
#include "WorldPacket.h"

#include "TbBotSession.h"

namespace tbhost
{
namespace readycheck
{
// The poll of the engine's "ready check" trigger (WorldPacketTrigger::Check calls PollPacketEventCompat). Peeks the
// oldest start the core sent to this bot's session that the engine has not taken yet and raises the trigger with the
// packet a real client would have received plus the initiator as the event's owner. The start stays held until the
// answer runs: the engine's queue can keep the event behind another action for a tick or more, so a start removed here
// could be lost when the next poll's check merges into the same queue entry. A start whose check has already ended, or
// whose party is not the one the check was sent for, is dropped, not answered late in another group; the next start, if
// any, is taken on the next poll. So a home and an instance check that both arrived before the bot's turn are answered,
// one per turn. A start the deferred confirm already took (Defer) is skipped here and answered by the reply.
//
// The packet is built in ReadyCheckStarted::Write's order (ForeverCore src/server/game/Server/Packets/PartyPackets.cpp:
// 423-431): int8 PartyIndex, PartyGUID, InitiatorGUID, Duration (WorldPackets::Duration<Milliseconds>, whose writer
// sends the int64 count, PacketUtilities.h:340-344). The host appends the session's serial for this start, which the
// action hands back so the answer drops exactly this check (a newer check in the same category gets a new serial and
// refuses the stale event).
template <class TriggerType>
inline void Poll(Player* bot, TriggerType& trigger)
{
    // The cheap exit of every tick, before the lock or a group lookup: most bots have no pending check.
    if (!bot || !bot->IsInWorld())
        return;
    auto* session = dynamic_cast<TortoiseBots::BotSession*>(bot->GetSession());
    if (!session || !session->HasReadyCheckStart())
        return;
    TortoiseBots::ReadyCheckStart start;
    uint64_t serial = 0;
    while (session->PeekReadyCheckStart(start, serial))
    {
        Group* group = TortoiseBots::readycheck::GroupOf(bot, start.partyIndex);
        if (!group || group->GetGUID() != start.party || !group->IsReadyCheckStarted())
        {
            session->ConsumeReadyCheckStart(serial);
            continue;
        }
        WorldPacket event(SMSG_READY_CHECK_STARTED);
        event << int8(group->GetGroupCategory());
        event << start.party;
        event << start.initiator;
        event << start.durationMs;
        event << serial;
        Player* initiator = start.initiator.IsEmpty() ? nullptr : ObjectAccessor::FindConnectedPlayer(start.initiator);
        // The report goes to the player who started the check only while that player is still in the party.
        if (initiator && !group->IsMember(start.initiator))
            initiator = nullptr;
        trigger.ExternalEvent(event, initiator);
        return;
    }
}
} // namespace readycheck
} // namespace tbhost
#endif
