// The managed pool's startup reset: when TortoiseBots.Pool.Reset is `once:<token>` (a token not
// yet applied) or `always`, every `ready` pool character is deleted one per world tick and the pool is refilled.
//
// Ownership is the registry's, never a name or a level: a target is a `ready` tb_pool_character row whose
// tb_pool_account row still passes the pool's name/id/stamp proof (PoolRegistryPolicy.h). A character on a pool
// account without a ready row is not a pool character and is kept (and counted). A normal player account has no row,
// so it can never be in pool::Accounts() or pool::Characters().
//
// Everything runs on the world thread, started only from configuration read during initial world startup (never by
// `.reload config`, and no live command exists). The phases mirror TurtleBots' reset without the auction settle:
//   Planning   - log out pool bots and wait until no target is in the world (bounded);
//   Deleting   - one target per tick, every safety fact re-read first;
//   Verifying  - the core commits asynchronously, so a bounded retry until no target row is left;
//   Rebuilding - record the generation last, clear lineage rows if that table is there, then normal creation refills.
// A refusal before maintenance leaves the pool fully available; a failure after it keeps the pool paused and the
// generation unrecorded, so the next start plans again from the remaining rows.
//
// `.tb pool purge` reuses this file: the same target facts, the same DeleteOne, but it records no generation, refills
// nothing and leaves the pool paused across restarts until `.tb pool start`.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace TortoiseBots
{
namespace pool
{
namespace Reset
{

// Startup only (TbScripts.cpp, OnWorldInitialized, after pool::Reconcile): parses the setting, snapshots the ready pool
// rows and runs every preflight. No character and no row is deleted here.
void PlanAtStartup(std::string const& configuredValue);

// One bounded step on the world tick (TbScripts.cpp, OnBeforeMapsUpdate, before the scheduler): at most one deletion.
void Update(std::uint32_t diff);

// Forgets the plan (a clean shutdown, and a simulated restart in the tests). The recorded generation stays in the
// database; the next start reads it again.
void Shutdown();

// False while the reset is planning, deleting, verifying or rebuilding, and after it failed: the scheduler plans no
// logins and creation does not start. The drain of bots already in the world keeps running.
bool PoolAvailable();

bool Active();

// `.tb pool status`: `reset=once:<token> phase=<phase> targets=<n> applied=<generation>`.
std::string StatusLine();

// `.tb pool purge`: retiring the managed pool from a live realm. It reuses the reset's target facts and its deletion path
// (one character per world tick, every fact re-read), never deletes an account or a character that is not a ready pool row,
// records no generation and refills nothing. The preview reads and changes nothing; only the confirm deletes, and only after
// the same preflight passed again.
struct PurgeReport
{
    bool poolOn = false;             // false: the pool is off, and `lines` says why
    bool clear = false;              // nothing blocks the purge (a confirm with `started` deletes from the next tick)
    bool started = false;            // true only for a confirm that scheduled the purge
    std::uint32_t targets = 0;       // ready pool characters that would be (or are being) deleted
    std::uint32_t claimed = 0;       // of those, guild-claimed: a player's guild obligation, so the purge is blocked
    std::uint32_t kept = 0;          // characters on pool accounts that are not pool rows: never touched
    std::vector<std::string> lines;  // one per blocking fact, or the preview's summary
};

// `.tb pool purge`: the preview. It deletes nothing and stores no row (the registry's own missing-table schema guard
// excepted); only the confirm deletes.
PurgeReport PreviewPurge();

// `.tb pool purge confirm`: the same preflight, then the pause latch is stored and the deletion is scheduled; no character is
// deleted in this call.
PurgeReport StartPurge();

// The persisted pause: stored before a purge deletes anything, cleared only by `.tb pool start`. The startup reset, the startup
// refill, explicit creation and the scheduler's auto-start all stay off while it is set (and while it cannot be read: fails
// closed). A `tb_pool_state` without the pause column reads as clear, since no purge could have stored a pause there.
bool PurgePaused();

// `.tb pool start`: clears the latch; false and `why` when it could not be written.
bool ClearPurgePause(std::string& why);

// `.tb pool pairs fix [dry]`: pool bots (ready rows on the pool's accounts only) whose race/class pair is not one Forever
// offers (ai/playerbot/policy/world/ForeverRacePairs.h). A dry run lists every bad pair with its per-pair count and the
// bots skipped (guild-claimed, hired, mastered/owned by a player, in a guild, or grouped with a real player) and changes
// nothing. Without dry, the eligible bots are deleted through the reset's own one-per-tick path (same facts re-read,
// same auction refusal and module-row cleanup) and re-created with valid pairs via the normal pool creation job; the
// skipped bots and every player character are never touched.
struct PairsFixReport
{
    bool ok = false;
    bool dryRun = true;
    bool started = false;            // true only when the repair job was scheduled
    std::uint32_t scanned = 0;       // ready pool characters inspected
    std::uint32_t bad = 0;           // of those, with a pair Forever does not offer
    std::uint32_t targets = 0;       // of those, eligible for deletion and re-creation
    std::uint32_t skipped = 0;       // of those, left untouched (reason in `lines`)
    std::string message;             // why nothing ran, when `ok` is false
    std::string summary;
    std::vector<std::string> pairLines;  // one per disallowed pair: the pair and its count
    std::vector<std::string> lines;      // one per bad bot: what would happen / skipped reason
};

PairsFixReport FixPairs(bool dryRun);

} // namespace Reset
} // namespace pool
} // namespace TortoiseBots
