// Standalone test of the startup pool reset (forever/src/host/pool/TbPoolReset.cpp) against a fake core:
//   g++ -std=c++17 -O0 -DTORTOISEBOTS_SLICE1 -I forever/tools/pool_registry_fakes -I forever/src -I .
//       forever/tools/pool_reset_check.cpp forever/src/host/pool/TbPoolRegistry.cpp
//       forever/src/host/pool/TbPoolCreate.cpp forever/src/host/pool/TbPoolLineageStore.cpp
//       forever/src/host/pool/TbPoolReset.cpp -o /tmp/pool_reset_check
//       && /tmp/pool_reset_check
//
// The three translation units are the module's own; the fake core is pool_registry_fakes (characters and auth
// databases, the session table, guild and auction tables, Player::DeleteFromDB). What is exercised is the safety
// contract the reset exists for:
//  - a guild led by a pool character that holds a real player's character (or a dangling member row) refuses the
//    whole reset before any deletion, with no generation recorded;
//  - an auction listing, a human session, or a character that moved accounts refuses it the same way;
//  - `once:t1` deletes every ready pool row once, keeps a character on a pool account that has no ready row, cleans the
//    module's rows, records t1, and a second plan with the same token deletes nothing;
//  - the real player's character is never deleted and never named by a plan.
#include "DatabaseEnv.h"
#include "AccountMgr.h"
#include "CharacterCache.h"
#include "Config.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "Random.h"
#include "StringFormat.h"
#include "TbBotMgr.h"
#include "World.h"
#include "runtime/BotNameService.h"

#include "host/pool/TbPoolCreate.h"
#include "host/pool/TbPoolLineageStore.h"
#include "host/pool/TbPoolRegistry.h"
#include "host/pool/TbPoolReset.h"
#include "runtime/ClaimLifecycle.h"
#include "runtime/HireLifecycle.h"
#include "host/hire/TbHireAccounts.h"
#include "ai/playerbot/policy/world/ForeverRacePairs.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace pool = TortoiseBots::pool;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

namespace
{
char const* const kStampOne = "0123456789ABCDEF";
char const* const kStampTwo = "FEDCBA9876543210";

void Reset()
{
    // A completed reset starts its rebuild as a creation job that fills the pool on world ticks; the next case starts
    // from a clean module, so finish that job against the database it was started on before replacing it.
    for (int i = 0; i < 400 && pool::Creating(); ++i)
        pool::CreateUpdate(1000000);
    CharacterDatabase = FakePoolDatabase();
    fakeAccounts.clear();
    fakeNextAccountId = 1;
    fakeCharacterCache.clear();
    fakeBotMgrState = FakeBotMgrState();
    fakeNextCharacterGuid = 1;
    fakePendingCreations.clear();
    fakeLoginHeld.clear();
    fakePoolEvents.clear();
    fakeBots.clear();
    fakeLogouts.clear();
    fakeDeletes.clear();
    fakeConnectedPlayers.clear();
    fakePlayerObjects.clear();
    fakeSessions.clear();
    fakeOwnedBots.clear();
    fakeBotMasters.clear();
    TortoiseBots::fakeClaimedBots.clear();
    TortoiseBots::fakeHiredBots.clear();
    TortoiseBots::hire::fakeHireAccounts.clear();
    TortoiseBots::fakeBotNames.clear();
    TortoiseBots::fakeBotNameIndex = 0;
    fakeAuthDown = false;
    fakeEmailDown = false;
    fakeConfig.bools.clear();
    fakeConfig.ints.clear();
    fakeConfig.strings.clear();
    fakeConfig.bools["TortoiseBots.Pool.Enable"] = true;
    fakeConfig.ints["TortoiseBots.Pool.CreatePerMinute"] = 600;
    fakeConfig.ints["TortoiseBots.Pool.MaxCharacters"] = 6;
    fakeConfig.strings["TortoiseBots.Pool.Reset"] = "off";
    CharacterDatabase.extraTables["tb_pool_state"] = { "pool_name", "applied_generation", "completed_at", "pool_paused" };
    CharacterDatabase.extraTables["ai_playerbot_db_store"] = { "guid" };
    CharacterDatabase.extraTables["ai_playerbot_custom_strategy"] = { "owner" };
    CharacterDatabase.extraTables["tb_commander_binding"] = { "commander_guid" };
    CharacterDatabase.extraTables["tortoise_bots_guild_order"] = { "bot_guid" };
    CharacterDatabase.extraTables["tortoise_bots_guild_order_refund"] = { "bot_guid" };
    CharacterDatabase.extraTables["tortoise_bots_guild_disenchant"] = { "bot_guid" };
    CharacterDatabase.extraTables["tortoise_bots_lineage"] = { "guid", "parent_guid", "founder_guid", "name", "race", "class", "created_at", "reached_60_at" };
    pool::LoadConfig();
    pool::LoadConfig();          // a reload: keys, schema cache and rows start from the fake database
    pool::Reset::Shutdown();
}

void SeedPoolCharacter(std::string const& username, uint32 accountId, std::string const& name, uint64 guid, std::string const& stamp,
    uint8 race = 1, uint8 klass = 1)
{
    fakeAccounts.push_back(FakeAccount{ accountId, username, stamp });
    fakeNextAccountId = std::max(fakeNextAccountId, accountId + 1);
    FakePoolDatabase::AccountRow account;
    account.username = username;
    account.hasId = true;
    account.id = accountId;
    account.stamp = stamp;
    account.state = "ready";
    account.created = 1;
    CharacterDatabase.accounts.push_back(account);

    FakePoolDatabase::CharacterRow row;
    row.name = name;
    row.hasGuid = true;
    row.guid = guid;
    row.accountId = accountId;
    row.race = race;
    row.klass = klass;
    row.gender = 0;
    row.state = "ready";
    row.created = 1;
    CharacterDatabase.characters.push_back(row);

    CharacterDatabase.coreCharacters.push_back(FakePoolDatabase::CoreCharacterRow{ name, guid, accountId, false, false, race, klass });
}

// A real player's account and character: no registry row anywhere.
void SeedRealPlayer(uint32 accountId, std::string const& username, std::string const& name, uint64 guid)
{
    fakeAccounts.push_back(FakeAccount{ accountId, username, "REALPLAYERSTAMP00" });
    CharacterDatabase.coreCharacters.push_back(FakePoolDatabase::CoreCharacterRow{ name, guid, accountId, false });
}

void SeedTwoPoolCharacters()
{
    SeedPoolCharacter("TBPOOL0001", 1, "Poolone", 101, kStampOne);
    SeedPoolCharacter("TBPOOL0002", 2, "Pooltwo", 102, kStampTwo);
    SeedRealPlayer(900, "REALPLAYER", "Realchar", 900);
}

void RunToCompletion()
{
    for (int i = 0; i < 40 && pool::Reset::Active(); ++i)
        pool::Reset::Update(1000);
}

bool HasCoreCharacter(uint64 guid)
{
    for (FakePoolDatabase::CoreCharacterRow const& row : CharacterDatabase.coreCharacters)
        if (row.guid == guid)
            return true;
    return false;
}

bool HasStateRow(std::string const& generation)
{
    for (FakePoolDatabase::StateRow const& row : CharacterDatabase.stateRows)
        if (row.poolName == "random" && row.appliedGeneration == generation)
            return true;
    return false;
}

void TestRealPlayerGuildRefusesBeforeAnyDeletion()
{
    Reset();
    SeedTwoPoolCharacters();
    FakePoolDatabase::GuildRow guild;
    guild.guildid = 5;
    guild.name = "X";
    guild.leaderGuid = 101;
    CharacterDatabase.guilds.push_back(guild);
    CharacterDatabase.guildMembers.push_back(FakePoolDatabase::GuildMemberRow{ 5, 101 });
    CharacterDatabase.guildMembers.push_back(FakePoolDatabase::GuildMemberRow{ 5, 900 });

    pool::Reset::PlanAtStartup("once:t-guild");
    CHECK(fakeDeletes.empty());
    CHECK(CharacterDatabase.stateRows.empty());
    CHECK(!pool::Reset::Active());
    CHECK(pool::Reset::PoolAvailable());          // a refusal before maintenance leaves the pool available
    CHECK(HasCoreCharacter(900));                 // the real player's character is untouched
    CHECK(HasCoreCharacter(101) && HasCoreCharacter(102));
    CHECK(pool::Reset::StatusLine().find("phase=failed") != std::string::npos);
    CHECK(pool::Reset::StatusLine().find("targets=2") != std::string::npos);

    // Even a second tick cannot delete anything: the plan is dead, and the pool is usable.
    pool::Reset::Update(1000);
    CHECK(fakeDeletes.empty());
}

void TestDanglingGuildMemberRefuses()
{
    Reset();
    SeedTwoPoolCharacters();
    FakePoolDatabase::GuildRow guild;
    guild.guildid = 6;
    guild.name = "Dangling";
    guild.leaderGuid = 101;
    CharacterDatabase.guilds.push_back(guild);
    CharacterDatabase.guildMembers.push_back(FakePoolDatabase::GuildMemberRow{ 6, 101 });
    CharacterDatabase.guildMembers.push_back(FakePoolDatabase::GuildMemberRow{ 6, 777 });   // no characters row

    pool::Reset::PlanAtStartup("once:t-dangling");
    CHECK(fakeDeletes.empty());
    CHECK(CharacterDatabase.stateRows.empty());
    CHECK(pool::Reset::StatusLine().find("phase=failed") != std::string::npos);
}

void TestAnUnprovenReadyRowRefuses()
{
    Reset();
    SeedTwoPoolCharacters();
    fakeAuthDown = true;                          // the registry cannot prove either account this start

    pool::Reset::PlanAtStartup("once:t-auth");
    CHECK(fakeDeletes.empty());
    CHECK(CharacterDatabase.stateRows.empty());
    CHECK(pool::Reset::StatusLine().find("phase=failed") != std::string::npos);
    CHECK(HasCoreCharacter(101) && HasCoreCharacter(102));
}

void TestAuctionRefuses()
{
    Reset();
    SeedTwoPoolCharacters();
    CharacterDatabase.auctionOwners.insert(102);

    pool::Reset::PlanAtStartup("once:t-auction");
    CHECK(fakeDeletes.empty());
    CHECK(CharacterDatabase.stateRows.empty());
}

void TestHumanSessionRefuses()
{
    Reset();
    SeedTwoPoolCharacters();
    fakeSessions[1] = WorldSession(false);        // a player, not a bot

    pool::Reset::PlanAtStartup("once:t-human");
    CHECK(fakeDeletes.empty());
    CHECK(CharacterDatabase.stateRows.empty());
}

void TestMovedAccountRefuses()
{
    Reset();
    SeedTwoPoolCharacters();
    for (FakePoolDatabase::CoreCharacterRow& row : CharacterDatabase.coreCharacters)
        if (row.guid == 101)
            row.accountId = 2;                    // the character moved off its pool account

    pool::Reset::PlanAtStartup("once:t-moved");
    CHECK(fakeDeletes.empty());
    CHECK(CharacterDatabase.stateRows.empty());
}

void TestOnceResetRunsOnceAndKeepsUntrackedCharacters()
{
    Reset();
    SeedTwoPoolCharacters();
    // A character on a pool account with no ready pool row: somebody's, kept and counted.
    CharacterDatabase.coreCharacters.push_back(FakePoolDatabase::CoreCharacterRow{ "Untracked", 103, 1, false });
    // The module's own rows for a target, all of which the reset cleans.
    CharacterDatabase.moduleDbStoreGuids = { 101 };
    CharacterDatabase.moduleCustomStrategyOwners = { 101 };
    CharacterDatabase.moduleCommanderGuids = { 101 };
    CharacterDatabase.moduleOrderBotGuids = { 101 };
    CharacterDatabase.moduleDisenchantBotGuids = { 101 };
    CharacterDatabase.lineageRows.push_back(FakePoolDatabase::LineageRow{ 101, 100, 100, "Altone", 1, 1, 5, 0 });

    pool::Reset::PlanAtStartup("once:t-ok");
    CHECK(pool::Reset::Active());
    CHECK(!pool::Reset::PoolAvailable());
    CHECK(pool::Reset::StatusLine().find("phase=planning") != std::string::npos);
    CHECK(pool::Reset::StatusLine().find("targets=2") != std::string::npos);

    RunToCompletion();
    CHECK(!pool::Reset::Active());
    CHECK(pool::Reset::PoolAvailable());
    CHECK(pool::Reset::StatusLine().find("phase=complete") != std::string::npos);
    CHECK(pool::Reset::StatusLine().find("applied=t-ok") != std::string::npos);
    CHECK(fakeDeletes.size() == 2);
    CHECK(std::find(fakeDeletes.begin(), fakeDeletes.end(), 101) != fakeDeletes.end());
    CHECK(std::find(fakeDeletes.begin(), fakeDeletes.end(), 102) != fakeDeletes.end());
    CHECK(!HasCoreCharacter(101) && !HasCoreCharacter(102));
    CHECK(HasCoreCharacter(103));                 // kept: not a pool row
    CHECK(HasCoreCharacter(900));                 // the real player's character
    CHECK(HasStateRow("t-ok"));
    CHECK(CharacterDatabase.moduleDbStoreGuids.empty());
    CHECK(CharacterDatabase.moduleCustomStrategyOwners.empty());
    CHECK(CharacterDatabase.moduleCommanderGuids.empty());
    CHECK(CharacterDatabase.moduleOrderBotGuids.empty());
    CHECK(CharacterDatabase.moduleDisenchantBotGuids.empty());
    // The new world has no lineage history: the alt row went with the pool's characters.
    CHECK(CharacterDatabase.lineageRows.empty());
    // Every ready pool row is gone; the kept character has no row.
    for (FakePoolDatabase::CharacterRow const& row : CharacterDatabase.characters)
        CHECK(row.state != "ready");

    // A restart with the same token: the generation is recorded, so nothing is deleted.
    pool::Reset::Shutdown();
    pool::LoadConfig();
    pool::LoadConfig();
    std::size_t const deletesBefore = fakeDeletes.size();
    pool::Reset::PlanAtStartup("once:t-ok");
    CHECK(!pool::Reset::Active());
    CHECK(pool::Reset::PoolAvailable());
    RunToCompletion();
    CHECK(fakeDeletes.size() == deletesBefore);
    CHECK(pool::Reset::StatusLine().find("applied=t-ok") != std::string::npos);
}

void TestAnEmptyPoolStillRecordsTheGeneration()
{
    Reset();
    SeedRealPlayer(900, "REALPLAYER", "Realchar", 900);

    pool::Reset::PlanAtStartup("once:t-empty");
    CHECK(pool::Reset::Active());
    RunToCompletion();
    CHECK(pool::Reset::StatusLine().find("phase=complete") != std::string::npos);
    CHECK(HasStateRow("t-empty"));
    CHECK(fakeDeletes.empty());
    CHECK(HasCoreCharacter(900));
}

// A lineage claim written before the character, a crash before its lineage row: the reconciliation finishes the character
// and writes the row from the claim's intent.
void TestAReconciledLineageClaimRecordsItsLineageRow()
{
    Reset();
    pool::lineage::store::Reset();                 // the store's memory matches the fresh fake database
    fakeAccounts.push_back(FakeAccount{ 1, "TBPOOL0001", kStampOne });
    FakePoolDatabase::AccountRow account;
    account.username = "TBPOOL0001";
    account.hasId = true;
    account.id = 1;
    account.stamp = kStampOne;
    account.state = "ready";
    account.created = 1;
    CharacterDatabase.accounts.push_back(account);

    FakePoolDatabase::CharacterRow claim;
    claim.name = "Altclaim";
    claim.accountId = 1;
    claim.race = 1;
    claim.klass = 2;
    claim.state = "creating";
    claim.created = 5;
    claim.lineageParent = 200;
    claim.lineageFounder = 200;
    CharacterDatabase.characters.push_back(claim);
    CharacterDatabase.coreCharacters.push_back(FakePoolDatabase::CoreCharacterRow{ "Altclaim", 105, 1, false });

    pool::Reconcile();

    CHECK(CharacterDatabase.characters.size() == 1);
    CHECK(CharacterDatabase.characters[0].state == "ready");
    CHECK(CharacterDatabase.characters[0].guid == 105);
    CHECK(CharacterDatabase.lineageRows.size() == 1);
    if (!CharacterDatabase.lineageRows.empty())
    {
        FakePoolDatabase::LineageRow const& alt = CharacterDatabase.lineageRows[0];
        CHECK(alt.guid == 105 && alt.parentGuid == 200 && alt.founderGuid == 200);
        CHECK(alt.name == "Altclaim" && alt.race == 1 && alt.klass == 2 && alt.createdAt == 5);
    }
    CHECK(pool::lineage::store::IsAlt(105));   // the store indexed it too
}

// A characters database from before the lineage claim: the pool's schema check adds the two columns itself (the guarded ALTER),
// so updating the module without the migration does not take the pool offline.
void TestAnOldCharacterTableGetsTheClaimColumns()
{
    Reset();
    CharacterDatabase.characterColumns.erase("lineage_parent");
    CharacterDatabase.characterColumns.erase("lineage_founder");
    pool::LoadConfig();                        // a reload: the one-time upgrade may run again
    CHECK(pool::Enabled());
    CHECK(CharacterDatabase.characterColumns.count("lineage_parent") == 1);
    CHECK(CharacterDatabase.characterColumns.count("lineage_founder") == 1);
    CHECK(std::find(fakePoolEvents.begin(), fakePoolEvents.end(), std::string("ALTER tb_pool_character")) != fakePoolEvents.end());
}

// The pool's own names for a refill job; the fake core answers them in order.
void RefillNames(int count)
{
    TortoiseBots::fakeBotNames.clear();
    for (int i = 0; i < count; ++i)
        TortoiseBots::fakeBotNames.push_back("Refill" + std::to_string(i));
    TortoiseBots::fakeBotNameIndex = 0;
}

void RunCreation()
{
    for (int i = 0; i < 40 && pool::Creating(); ++i)
        pool::CreateUpdate(1000000);
}

// A restart in the middle of the reset's refill: the generation is recorded, so no reset runs, but the pool is short of
// the online target. The startup refill starts the same cap-filling job the reset's rebuild would have.
void TestStartupRefillResumesAShortPool()
{
    Reset();
    SeedTwoPoolCharacters();                 // 2 present, cap 6
    pool::Reset::PlanAtStartup("off");
    RefillNames(8);

    pool::CreateStart const start = pool::RefillAtStartup(4);
    CHECK(start.started);
    CHECK(pool::Creating());
    CHECK(start.message.find("the 4 that fit") != std::string::npos);   // the reset's sizing: ask for the cap, clamp to what fits

    RunCreation();
    CHECK(!pool::Creating());
    CHECK(pool::PoolCharacters() == 6);
}

void TestStartupRefillLeavesAnEnoughPoolAlone()
{
    Reset();
    SeedTwoPoolCharacters();
    pool::Reset::PlanAtStartup("off");

    pool::CreateStart const start = pool::RefillAtStartup(2);
    CHECK(!start.started);
    CHECK(start.message.empty());
    CHECK(!pool::Creating());
}

// The target may exceed the cap: the pool grows to the cap, never past it, and a pool at the cap asks for nothing.
void TestStartupRefillRespectsTheCap()
{
    Reset();
    SeedTwoPoolCharacters();
    fakeConfig.ints["TortoiseBots.Pool.MaxCharacters"] = 3;
    pool::LoadConfig();
    pool::LoadConfig();
    pool::Reset::PlanAtStartup("off");
    RefillNames(4);

    pool::CreateStart const start = pool::RefillAtStartup(10);
    CHECK(start.started);
    RunCreation();
    CHECK(pool::PoolCharacters() == 3);

    pool::CreateStart const again = pool::RefillAtStartup(10);
    CHECK(!again.started);
    CHECK(again.message.empty());
}

void TestStartupRefillWaitsForTheReset()
{
    Reset();
    SeedTwoPoolCharacters();
    pool::Reset::PlanAtStartup("once:t-refill");
    CHECK(pool::Reset::Active());
    CHECK(!pool::Reset::PoolAvailable());

    pool::CreateStart const start = pool::RefillAtStartup(6);
    CHECK(!start.started);
    CHECK(start.message.empty());
    CHECK(!pool::Creating());
}

void TestStartupRefillWaitsForAFailedReset()
{
    Reset();
    SeedTwoPoolCharacters();
    pool::Reset::PlanAtStartup("once:t-refill-fail");
    CHECK(pool::Reset::Active());
    fakeSessions[1] = WorldSession(false);   // a human session appears after the plan: the drain fails
    pool::Reset::Update(1000);
    CHECK(pool::Reset::StatusLine().find("phase=failed") != std::string::npos);
    CHECK(!pool::Reset::PoolAvailable());

    pool::CreateStart const start = pool::RefillAtStartup(6);
    CHECK(!start.started);
    CHECK(start.message.empty());
    CHECK(!pool::Creating());
}

void TestStartupRefillIsOffWhenCreationIsOff()
{
    Reset();
    SeedTwoPoolCharacters();
    fakeConfig.ints["TortoiseBots.Pool.CreatePerMinute"] = 0;
    pool::LoadConfig();
    pool::LoadConfig();
    pool::Reset::PlanAtStartup("off");

    pool::CreateStart const start = pool::RefillAtStartup(6);
    CHECK(!start.started);
    CHECK(!pool::Creating());
}

} // namespace

void TestAGuildBotSurvivesTheReset()
{
    Reset();
    SeedTwoPoolCharacters();
    TortoiseBots::fakeClaimedBots = { 102 };

    pool::Reset::PlanAtStartup("once:t-guild");
    CHECK(pool::Reset::StatusLine().find("targets=1") != std::string::npos);
    RunToCompletion();
    CHECK(pool::Reset::StatusLine().find("phase=complete") != std::string::npos);
    CHECK(fakeDeletes.size() == 1 && fakeDeletes[0] == 101);
    CHECK(!HasCoreCharacter(101));
    CHECK(HasCoreCharacter(102));                 // the guild bot stays
    TortoiseBots::fakeClaimedBots.clear();
}

bool PauseStored()
{
    for (FakePoolDatabase::StateRow const& row : CharacterDatabase.stateRows)
        if (row.poolName == "random" && row.paused)
            return true;
    return false;
}

void TestPurgePreviewIsReadOnly()
{
    Reset();
    SeedTwoPoolCharacters();
    CharacterDatabase.coreCharacters.push_back(FakePoolDatabase::CoreCharacterRow{ "Untracked", 103, 1, false });
    std::size_t const eventsBefore = fakePoolEvents.size();

    pool::Reset::PurgeReport const report = pool::Reset::PreviewPurge();
    CHECK(report.poolOn);
    CHECK(report.clear);
    CHECK(!report.started);
    CHECK(report.targets == 2);
    CHECK(report.kept == 1);                      // the character on pool account 1 that no ready row names
    CHECK(fakeDeletes.empty());
    CHECK(CharacterDatabase.stateRows.empty());   // no pause stored, no generation: the preview writes no row
    for (std::size_t i = eventsBefore; i < fakePoolEvents.size(); ++i)
        CHECK(fakePoolEvents[i].rfind("CREATE tb_pool_", 0) == 0);   // only the pool's own missing-table CREATE
    CHECK(!pool::Reset::Active());
    CHECK(pool::Reset::PoolAvailable());
    CHECK(!pool::Reset::PurgePaused());           // no pause was stored by a preview
}

void TestPurgePreviewShowsGuildClaimedBotsAndBlocks()
{
    Reset();
    SeedTwoPoolCharacters();
    TortoiseBots::fakeClaimedBots = { 102 };

    pool::Reset::PurgeReport const report = pool::Reset::PreviewPurge();
    CHECK(report.poolOn);
    CHECK(!report.clear);                         // a player's guild bot is a guild obligation
    CHECK(report.targets == 2);                   // the claimed bot is shown, not hidden
    CHECK(report.claimed == 1);
    bool named = false;
    for (std::string const& line : report.lines)
        if (line.find("guild-claimed") != std::string::npos && line.find("Pooltwo") != std::string::npos)
            named = true;
    CHECK(named);
    CHECK(fakeDeletes.empty());
    TortoiseBots::fakeClaimedBots.clear();
}

void TestPurgeConfirmRefusesBlockersAndWritesNothing()
{
    Reset();
    SeedTwoPoolCharacters();
    CharacterDatabase.auctionOwners = { 101 };

    pool::Reset::PurgeReport const report = pool::Reset::StartPurge();
    CHECK(report.poolOn);
    CHECK(!report.clear);
    CHECK(!report.started);
    CHECK(!pool::Reset::Active());
    CHECK(!PauseStored());                        // a blocked confirm stores no pause
    CHECK(fakeDeletes.empty());
    CHECK(HasCoreCharacter(101) && HasCoreCharacter(102));
}

void TestPurgeRefusesAnUnreadableAuctionCount()
{
    Reset();
    SeedTwoPoolCharacters();
    CharacterDatabase.failAuctionReads = true;

    pool::Reset::PurgeReport const report = pool::Reset::StartPurge();
    CHECK(!report.clear && !report.started);
    CHECK(fakeDeletes.empty());
    CHECK(!PauseStored());
}

void TestPurgeRefusesWithoutThePauseColumn()
{
    Reset();
    SeedTwoPoolCharacters();
    CharacterDatabase.extraTables["tb_pool_state"] = { "pool_name", "applied_generation", "completed_at" };

    pool::Reset::PurgeReport const report = pool::Reset::StartPurge();
    CHECK(!report.clear && !report.started);
    CHECK(fakeDeletes.empty());
    bool named = false;
    for (std::string const& line : report.lines)
        if (line.find("2026_12_10_00_tb_pool_pause.sql") != std::string::npos)
            named = true;
    CHECK(named);
}

void TestPurgeConfirmDeletesThePoolAndStaysPaused()
{
    Reset();
    SeedTwoPoolCharacters();
    CharacterDatabase.coreCharacters.push_back(FakePoolDatabase::CoreCharacterRow{ "Untracked", 103, 1, false });
    std::size_t const accountsBefore = CharacterDatabase.accounts.size();
    CharacterDatabase.moduleDbStoreGuids = { 101 };

    pool::Reset::PurgeReport const report = pool::Reset::StartPurge();
    CHECK(report.poolOn && report.clear && report.started);
    CHECK(report.targets == 2);
    CHECK(pool::Reset::Active());
    CHECK(!pool::Reset::PoolAvailable());         // maintenance: the scheduler and creation wait
    CHECK(PauseStored());                         // stored before the first deletion

    RunToCompletion();
    CHECK(!pool::Reset::Active());
    CHECK(pool::Reset::StatusLine().find("phase=complete") != std::string::npos);
    CHECK(fakeDeletes.size() == 2);
    CHECK(!HasCoreCharacter(101) && !HasCoreCharacter(102));
    CHECK(HasCoreCharacter(103));                 // not a pool row: kept
    CHECK(HasCoreCharacter(900));                 // the real player's character
    CHECK(CharacterDatabase.accounts.size() == accountsBefore);   // accounts stay
    CHECK(CharacterDatabase.moduleDbStoreGuids.empty());
    CHECK(pool::PoolCharacters() == 1);           // no rebuild: only the kept character is left
    CHECK(pool::Reset::StatusLine().find("applied=") != std::string::npos);
    for (FakePoolDatabase::StateRow const& row : CharacterDatabase.stateRows)
        CHECK(row.appliedGeneration.empty());     // a purge records no generation
    CHECK(pool::Reset::PoolAvailable());
    CHECK(pool::Reset::PurgePaused());            // still retired

    // A restart: the reset (configured `always`) and the startup refill both skip the retired pool.
    pool::Reset::Shutdown();
    pool::LoadConfig();
    pool::LoadConfig();
    std::size_t const deletesBefore = fakeDeletes.size();
    pool::Reset::PlanAtStartup("always");
    CHECK(!pool::Reset::Active());
    RunToCompletion();
    CHECK(fakeDeletes.size() == deletesBefore);
    CHECK(!pool::RefillAtStartup(6).started);
    CHECK(pool::Reset::PurgePaused());

    // `.tb pool start` clears the latch; the pool may refill again.
    std::string why;
    CHECK(pool::Reset::ClearPurgePause(why));
    CHECK(!pool::Reset::PurgePaused());
    CHECK(PauseStored() == false);
}

void TestPurgeRefusesWhileAResetIsRunning()
{
    Reset();
    SeedTwoPoolCharacters();
    pool::Reset::PlanAtStartup("once:t-running");
    CHECK(pool::Reset::Active());
    std::size_t const deletesBefore = fakeDeletes.size();

    pool::Reset::PurgeReport const report = pool::Reset::StartPurge();
    CHECK(report.poolOn);
    CHECK(!report.clear && !report.started);
    CHECK(fakeDeletes.size() == deletesBefore);
}

// A `.tb pool create` job would resume after `.tb pool start` and refill the pool the purge retired, so both words
// refuse while it runs (prune refuses the same state).
void TestPurgeRefusesWhileACreationRuns()
{
    Reset();
    SeedTwoPoolCharacters();
    RefillNames(8);
    pool::CreateStart const start = pool::StartCreate(2);
    CHECK(start.started);
    CHECK(pool::Creating());
    std::size_t const deletesBefore = fakeDeletes.size();

    pool::Reset::PurgeReport const preview = pool::Reset::PreviewPurge();
    CHECK(preview.poolOn);
    CHECK(!preview.clear);
    bool named = false;
    for (std::string const& line : preview.lines)
        if (line.find("creation is running") != std::string::npos)
            named = true;
    CHECK(named);                                 // the reply says why, not just that the purge is refused
    CHECK(fakeDeletes.empty());

    pool::Reset::PurgeReport const confirm = pool::Reset::StartPurge();
    CHECK(!confirm.clear && !confirm.started);
    CHECK(!PauseStored());                        // a refused confirm stores no pause and deletes nothing
    CHECK(fakeDeletes.size() == deletesBefore);
}

// #1285: `.tb pool pairs fix [dry]` lists pool bots with a disallowed pair, skips guarded ones with a reason, and repairs
// only the eligible ready pool rows (delete through the reset path, then recreate with a valid pair).
void TestPairsFixRepairsOnlyEligiblePoolBots()
{
    Reset();
    SeedPoolCharacter("TBPOOL0001", 1, "Badmage", 101, kStampOne, 6, 8);      // Tauren Mage: Forever does not offer it
    SeedPoolCharacter("TBPOOL0002", 2, "Goodbot", 102, kStampTwo, 1, 1);      // Human Warrior: valid
    SeedPoolCharacter("TBPOOL0003", 3, "Badclaim", 103, "ABCDEF0123456789", 6, 8);
    SeedPoolCharacter("TBPOOL0004", 4, "Badguild", 104, "1111222233334444", 6, 8);
    SeedPoolCharacter("TBPOOL0005", 5, "Badmaster", 105, "5555666677778888", 6, 8);
    TortoiseBots::fakeClaimedBots = { 103 };
    CharacterDatabase.guildMembers.push_back(FakePoolDatabase::GuildMemberRow{ 9, 104 });
    fakeBotMasters[105] = 900;
    RefillNames(4);

    pool::Reset::PairsFixReport const dry = pool::Reset::FixPairs(true);
    CHECK(dry.ok && dry.dryRun && !dry.started);
    CHECK(dry.scanned == 5 && dry.bad == 4 && dry.targets == 1 && dry.skipped == 3);
    CHECK(dry.pairLines.size() == 1);
    if (!dry.pairLines.empty())
        CHECK(dry.pairLines[0].find("Tauren Mage") != std::string::npos);
    CHECK(fakeDeletes.empty());
    CHECK(!pool::Reset::Active());
    CHECK(HasCoreCharacter(101) && HasCoreCharacter(103) && HasCoreCharacter(104) && HasCoreCharacter(105));

    pool::Reset::PairsFixReport const repair = pool::Reset::FixPairs(false);
    CHECK(repair.ok && repair.started && repair.targets == 1);
    CHECK(pool::Reset::Active());
    RunToCompletion();
    CHECK(!pool::Reset::Active());
    CHECK(fakeDeletes.size() == 1 && fakeDeletes[0] == 101);
    CHECK(!HasCoreCharacter(101));
    CHECK(HasCoreCharacter(102) && HasCoreCharacter(103) && HasCoreCharacter(104) && HasCoreCharacter(105));

    RunCreation();
    CHECK(!pool::Creating());
    bool foundReplacement = false;
    for (FakePoolDatabase::CoreCharacterRow const& row : CharacterDatabase.coreCharacters)
    {
        if (row.name != "Refill0")
            continue;
        foundReplacement = true;
        CHECK(TortoiseBots::world::IsForeverPair(row.race, row.klass));
    }
    CHECK(foundReplacement);
    CHECK(HasCoreCharacter(103) && HasCoreCharacter(104) && HasCoreCharacter(105));
}

int main()
{
    TestStartupRefillResumesAShortPool();
    TestStartupRefillLeavesAnEnoughPoolAlone();
    TestStartupRefillRespectsTheCap();
    TestStartupRefillWaitsForTheReset();
    TestStartupRefillWaitsForAFailedReset();
    TestStartupRefillIsOffWhenCreationIsOff();

    TestRealPlayerGuildRefusesBeforeAnyDeletion();
    TestDanglingGuildMemberRefuses();
    TestAnUnprovenReadyRowRefuses();
    TestAuctionRefuses();
    TestHumanSessionRefuses();
    TestMovedAccountRefuses();
    TestOnceResetRunsOnceAndKeepsUntrackedCharacters();
    TestAGuildBotSurvivesTheReset();
    TestPurgePreviewIsReadOnly();
    TestPurgePreviewShowsGuildClaimedBotsAndBlocks();
    TestPurgeConfirmRefusesBlockersAndWritesNothing();
    TestPurgeRefusesAnUnreadableAuctionCount();
    TestPurgeRefusesWithoutThePauseColumn();
    TestPurgeConfirmDeletesThePoolAndStaysPaused();
    TestPurgeRefusesWhileAResetIsRunning();
    TestPurgeRefusesWhileACreationRuns();
    TestAnEmptyPoolStillRecordsTheGeneration();
    TestAReconciledLineageClaimRecordsItsLineageRow();
    TestAnOldCharacterTableGetsTheClaimColumns();
    TestPairsFixRepairsOnlyEligiblePoolBots();

    if (g_fail)
    {
        std::printf("FAILED: %d of %d checks\n", g_fail, g_checks);
        return 1;
    }
    std::printf("RESULT: PASS (%d checks)\n", g_checks);
    return 0;
}
