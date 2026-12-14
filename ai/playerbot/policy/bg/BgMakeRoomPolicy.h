#pragma once

// Real players first in battlegrounds: pure decisions for freeing seats held by bots in a running or waiting battleground
// when a real player (or a human-led group) waits in its queue.
//
// Core-free: the host (forever/src/host/bg/TbBgQueue.cpp) translates the live Battleground, BattlegroundScore, Group and Player
// states into plain inputs, and this header answers:
//  - how many seats a team must free for a waiting human group (`BgSeatsToFree`);
//  - which existing instance of the bucket should serve the human group (`BgPickInstanceForTeam`), preferring an instance that
//    already has free physical room (where the core invites the human without evicting anyone), otherwise one with enough
//    evictable bots (preferring instances that already hold real players, then fewer bots to remove);
//  - whether to wait for temporarily busy bots instead of opening a second instance (`BgWaitForBotToFree`);
//  - which bots on that team to evict (`BgPickVictims`): never bound to a human, never grouped with a human, never carrying a WSG
//    flag, never in combat, never already leaving or mid-teleport; pending invites not yet inside first, then lowest score
//    (honorable kills + BG objectives), then most recent joiner.

#include <algorithm>
#include <cstdint>
#include <vector>

namespace TortoiseBots
{
namespace bg
{

// Seats that must be freed on one side so a waiting human (or group of `need` players) fits physically inside the instance.
// Returns 0 when `taken` already leaves room for `need` (the core's free-slot fill invites the human without evicting anyone), or
// when `need` exceeds the map's team size and can never fit.
inline std::uint32_t BgSeatsToFree(std::uint32_t taken, std::uint32_t maxPerTeam, std::uint32_t need)
{
    if (!need || !maxPerTeam || need > maxPerTeam)
        return 0;
    if (taken + need <= maxPerTeam)
        return 0;
    return taken + need - maxPerTeam;
}

// True when a team cannot fit `seatsToFree` right now, yet has at least that many free bots on the team (temporarily in combat
// or carrying a flag): waiting for one to drop combat or the flag keeps the human with the existing match rather than opening a
// second instance. False when the team is filled with real players or fewer bots than the group needs.
inline bool BgWaitForBotToFree(std::uint32_t seatsToFree, std::uint32_t evictableCount, std::uint32_t totalBotsOnTeam)
{
    return seatsToFree > 0 && evictableCount < seatsToFree && totalBotsOnTeam >= seatsToFree;
}

struct BgRoomCandidate
{
    std::uint64_t guid = 0;
    bool freeBot = false;           // BotMgr::IsFreeBot (false = bound to a human)
    bool groupedWithHuman = false;  // grouped with a non-bot player (outside the BG raid) or has a follower
    bool flagCarrier = false;       // carrying a Warsong Gulch flag aura
    bool inCombat = false;          // currently in combat inside the match
    bool leaving = false;           // already leaving
    bool teleporting = false;       // mid-teleport
    bool invitedOnly = false;       // invited to this instance, not yet entered
    std::uint32_t honorableKills = 0;
    std::uint32_t objectives = 0;   // sum of BG score objective stats (captures, returns, assaults, defends)
    std::uint32_t joinedAtMs = 0;   // timestamp when entered (or invited); larger = more recent joiner
};

inline bool BgCanEvictBot(BgRoomCandidate const& bot)
{
    return bot.freeBot && !bot.groupedWithHuman && !bot.flagCarrier && !bot.inCombat && !bot.leaving && !bot.teleporting;
}

inline std::uint32_t BgBotScore(BgRoomCandidate const& bot)
{
    return bot.honorableKills + bot.objectives;
}

// True when `a` should be evicted before `b`:
//  1) pending invitations not yet inside before bots already playing inside;
//  2) lowest score (honorable kills + objectives) first;
//  3) most recent joiner (largest joinedAtMs) first;
//  4) deterministic guid tie-break (highest guid first).
inline bool BgEvictBefore(BgRoomCandidate const& a, BgRoomCandidate const& b)
{
    if (a.invitedOnly != b.invitedOnly)
        return a.invitedOnly;
    std::uint32_t const scoreA = BgBotScore(a);
    std::uint32_t const scoreB = BgBotScore(b);
    if (scoreA != scoreB)
        return scoreA < scoreB;
    if (a.joinedAtMs != b.joinedAtMs)
        return a.joinedAtMs > b.joinedAtMs;
    return a.guid > b.guid;
}

// Picks exactly `seatsNeeded` victim guids in eviction order. Returns empty if fewer than `seatsNeeded` eligible bots exist, so
// a group queue never evicts part of a match only to still be unable to fit.
inline std::vector<std::uint64_t> BgPickVictims(std::vector<BgRoomCandidate> const& candidates, std::uint32_t seatsNeeded)
{
    std::vector<std::uint64_t> victims;
    if (!seatsNeeded)
        return victims;
    std::vector<BgRoomCandidate> eligible;
    eligible.reserve(candidates.size());
    for (BgRoomCandidate const& candidate : candidates)
        if (BgCanEvictBot(candidate))
            eligible.push_back(candidate);
    if (eligible.size() < seatsNeeded)
        return victims;
    std::partial_sort(eligible.begin(), eligible.begin() + seatsNeeded, eligible.end(), BgEvictBefore);
    victims.reserve(seatsNeeded);
    for (std::uint32_t i = 0; i < seatsNeeded; ++i)
        victims.push_back(eligible[i].guid);
    return victims;
}

struct BgInstanceRoomOption
{
    std::uint32_t instanceId = 0;
    std::uint32_t humansTotal = 0;     // real players across both sides in this instance
    std::uint32_t takenOnTeam = 0;     // max(players, invited) on human's team plus seats reserved earlier in this pass
    std::uint32_t maxPerTeam = 0;
    std::uint32_t evictableBots = 0;   // bots on human's team that BgCanEvictBot allows removing now
    std::uint32_t totalBotsOnTeam = 0; // free, ungrouped bots on human's team (including busy ones in combat or carrying flag)
};

struct BgInstancePick
{
    std::uint32_t instanceId = 0;      // 0 when no running/waiting instance can accept (nor wait to accept) the group
    std::uint32_t seatsToFree = 0;     // 0 when an instance already has enough physical room
    bool waitForBot = false;           // true when an instance has enough bots on the team, temporarily busy
};

// Chooses which running/waiting instance of the bucket should take a waiting human group of size `need`.
//  1) An instance that already has enough physical room wins immediately with seatsToFree = 0 (more humans first, then emptiest).
//  2) Otherwise an instance that can free all needed seats now wins (more humans first, then fewest seats to free, then most
//     evictable bots, then lowest instanceId).
//  3) Otherwise if any instance has enough free bots on the team that are temporarily busy, sets waitForBot = true.
inline BgInstancePick BgPickInstanceForTeam(std::vector<BgInstanceRoomOption> const& instances, std::uint32_t need)
{
    BgInstancePick pick;
    if (!need)
        return pick;

    bool haveFreeRoom = false;
    BgInstanceRoomOption bestFree{};
    for (BgInstanceRoomOption const& inst : instances)
    {
        if (!inst.instanceId || !inst.maxPerTeam || need > inst.maxPerTeam)
            continue;
        if (BgSeatsToFree(inst.takenOnTeam, inst.maxPerTeam, need) != 0)
            continue;
        if (!haveFreeRoom ||
            (inst.humansTotal != bestFree.humansTotal ? inst.humansTotal > bestFree.humansTotal :
             inst.takenOnTeam != bestFree.takenOnTeam ? inst.takenOnTeam < bestFree.takenOnTeam :
             inst.instanceId < bestFree.instanceId))
        {
            haveFreeRoom = true;
            bestFree = inst;
        }
    }
    if (haveFreeRoom)
    {
        pick.instanceId = bestFree.instanceId;
        pick.seatsToFree = 0;
        return pick;
    }

    bool haveEvict = false;
    BgInstanceRoomOption bestEvict{};
    std::uint32_t bestSeats = 0;
    for (BgInstanceRoomOption const& inst : instances)
    {
        if (!inst.instanceId || !inst.maxPerTeam || need > inst.maxPerTeam)
            continue;
        std::uint32_t const seats = BgSeatsToFree(inst.takenOnTeam, inst.maxPerTeam, need);
        if (!seats || inst.evictableBots < seats)
            continue;
        if (!haveEvict ||
            (inst.humansTotal != bestEvict.humansTotal ? inst.humansTotal > bestEvict.humansTotal :
             seats != bestSeats ? seats < bestSeats :
             inst.evictableBots != bestEvict.evictableBots ? inst.evictableBots > bestEvict.evictableBots :
             inst.instanceId < bestEvict.instanceId))
        {
            haveEvict = true;
            bestEvict = inst;
            bestSeats = seats;
        }
    }
    if (haveEvict)
    {
        pick.instanceId = bestEvict.instanceId;
        pick.seatsToFree = bestSeats;
        return pick;
    }

    for (BgInstanceRoomOption const& inst : instances)
    {
        if (!inst.instanceId || !inst.maxPerTeam || need > inst.maxPerTeam)
            continue;
        std::uint32_t const seats = BgSeatsToFree(inst.takenOnTeam, inst.maxPerTeam, need);
        if (BgWaitForBotToFree(seats, inst.evictableBots, inst.totalBotsOnTeam))
        {
            pick.waitForBot = true;
            return pick;
        }
    }
    return pick;
}

} // namespace bg
} // namespace TortoiseBots
