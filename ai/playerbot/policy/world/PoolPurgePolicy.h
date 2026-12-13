#pragma once

// The decisions behind `.tb pool purge`: retiring the managed pool from a live realm while the accounts and the
// characters that are not pool rows stay. Header-only and free of core/database types, like the reset policies
// (runtime/policy/infra/PoolResetPolicy.h, ai/playerbot/policy/world/PoolResetSafetyPolicy.h); the command handler and
// host/pool/TbPoolReset.cpp gather the facts these rules take, and tools/test_pool_purge_policy.cpp exercises them.
//
// Two rules matter most:
//  - `.tb pool purge` is a read-only preview and only `.tb pool purge confirm` deletes. Any fact that cannot be
//    verified (the registry, the accounts, the characters table, auctions, guild gold, guild membership, the pause
//    latch) blocks the whole purge, and so does anything that belongs to somebody else: a guild claim, an auction
//    listing, a guild obligation;
//  - a purge leaves the pool paused. The persisted latch keeps the startup reset, the startup refill and the
//    scheduler's auto-start off across restarts until an admin runs `.tb pool start`.
//
// The per-target deletion rules (a target is a ready row whose account is still the pool's, with no human session, no
// auction and no guild gold, and a guild led by a target only ever holds pool characters) are the startup reset's,
// PoolResetSafetyPolicy.h; this file never duplicates them.

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace world
{

// The words after `purge`: nothing is the preview, `confirm` is the only deleting form.
enum class PoolPurgeCommand : std::uint8_t
{
    Preview,
    Confirm,
    Invalid,
};

inline std::string LowerPoolPurgeWord(std::string const& word)
{
    std::string lowered = word;
    for (char& c : lowered)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lowered;
}

inline PoolPurgeCommand ParsePoolPurgeCommand(std::vector<std::string> const& words)
{
    if (words.empty())
        return PoolPurgeCommand::Preview;
    if (words.size() != 1)
        return PoolPurgeCommand::Invalid;
    return LowerPoolPurgeWord(words[0]) == "confirm" ? PoolPurgeCommand::Confirm : PoolPurgeCommand::Invalid;
}

// What the preflight gathered about the whole pool. A count that was not answered leaves its `*Answered` flag false
// (the purge blocks); a count of zero on an answered read is a clear pool.
struct PoolPurgeFacts
{
    bool poolEnabled = false;         // TortoiseBots.Pool.Enable and the pool tables
    bool resetRunning = false;        // a startup reset is planning/deleting/verifying/rebuilding, or failed and paused the pool
    bool createRunning = false;       // a `.tb pool create` job is still filling the pool
    bool registryAnswered = false;    // tb_pool_character answered which rows are ready
    bool accountsAnswered = false;    // the auth account rows answered, and every target account still proves the pool's
    bool charactersAnswered = false;  // the characters table answered which characters the pool's accounts hold
    bool auctionsAnswered = false;    // the auction count answered
    bool debtsAnswered = false;       // every guild-gold probe answered
    bool guildsAnswered = false;      // the guild membership queries answered
    bool pauseWritable = false;       // confirm only: tb_pool_state can store the pause latch
    bool unprovenOwnership = false;   // a ready row whose account or character the module cannot prove is the pool's
    bool humanSession = false;        // a target account carries a session that is not a headless bot
    std::uint32_t targets = 0;        // ready pool characters the purge would delete (guild-claimed ones included)
    std::uint32_t claimed = 0;        // of those, guild-claimed: a player's guild bot is an unresolved obligation
    std::uint32_t auctions = 0;       // auction listings a target owns (the character deletion leaves them behind)
    std::uint32_t guildDebts = 0;     // targets still holding guild gold the refund pass has not returned
    bool guildOutsider = false;       // a guild led by a target holds a member outside the managed pool
};

enum class PoolPurgeVerdict : std::uint8_t
{
    Clear,    // every fact answered and nothing belongs to somebody else: the preview may be confirmed
    Blocked,  // at least one fact blocks the whole purge; nothing may be deleted
};

// Ordered, most fundamental refusal first: `reason` names the first class that blocks. A blocked purge deletes nothing,
// so the order is a diagnostic choice, never a licence to delete the rest.
inline PoolPurgeVerdict DecidePoolPurge(PoolPurgeFacts const& facts, char const** reason = nullptr)
{
    char const* why = nullptr;
    if (!facts.poolEnabled)
        why = "the pool is off (TortoiseBots.Pool.Enable = 0, or its tables are missing)";
    else if (facts.resetRunning)
        why = "a pool reset is in progress or failed; restart the server before purging";
    else if (facts.createRunning)
        why = "a pool creation is running; wait for it to finish before purging";
    else if (!facts.registryAnswered)
        why = "the pool registry did not answer";
    else if (!facts.accountsAnswered)
        why = "the pool accounts could not be verified";
    else if (!facts.charactersAnswered)
        why = "the characters database did not answer which characters the pool's accounts hold";
    else if (facts.unprovenOwnership)
        why = "a ready pool row's account or character could not be proven the pool's";
    else if (facts.humanSession)
        why = "a pool account carries a human session; human sessions are never touched";
    else if (facts.claimed)
        why = "a guild-claimed pool character holds a player's guild obligation";
    else if (!facts.auctionsAnswered)
        why = "the auction listings of the pool characters could not be read";
    else if (facts.auctions)
        why = "a pool character owns an auction listing the character deletion would leave behind";
    else if (!facts.debtsAnswered)
        why = "the guild gold of the pool characters could not be read";
    else if (facts.guildDebts)
        why = "a pool character still holds guild gold the refund pass has not returned";
    else if (!facts.guildsAnswered)
        why = "the guild membership of the pool characters could not be verified";
    else if (facts.guildOutsider)
        why = "a guild led by a pool character holds a member outside the managed pool";
    else if (!facts.pauseWritable)
        why = "the pool pause could not be stored (tb_pool_state needs its pause column)";
    if (reason)
        *reason = why;
    return why ? PoolPurgeVerdict::Blocked : PoolPurgeVerdict::Clear;
}

// The persisted pause read at startup. Missing means the installation never applied the pause migration, so no purge
// can have stored a pause (and a confirm refuses to run without it): that is Clear, not a lockout.
enum class PoolPauseLatch : std::uint8_t
{
    Clear,
    Paused,
    Unreadable,  // the database did not answer: fail closed, never "start anyway"
};

inline PoolPauseLatch PoolPauseLatchFromRead(bool columnMissing, bool readAnswered, bool paused)
{
    if (columnMissing)
        return PoolPauseLatch::Clear;
    if (!readAnswered)
        return PoolPauseLatch::Unreadable;
    return paused ? PoolPauseLatch::Paused : PoolPauseLatch::Clear;
}

// The startup reset, the startup refill and the scheduler's auto-start are all off while the latch is set (or unreadable).
inline bool PoolPurgeBlocksStart(PoolPauseLatch latch)
{
    return latch != PoolPauseLatch::Clear;
}

// A reply that lists one line per target is capped: a broken read on a big pool would otherwise send hundreds of chat
// lines to the GM. The first `limit` lines stay, then one line counts the rest.
inline std::vector<std::string> CappedPoolPurgeLines(std::vector<std::string> const& lines, std::size_t limit = 20)
{
    if (lines.size() <= limit)
        return lines;
    std::vector<std::string> capped(lines.begin(), lines.begin() + limit);
    capped.push_back("... and " + std::to_string(lines.size() - limit) + " more line(s)");
    return capped;
}

} // namespace world
} // namespace TortoiseBots
