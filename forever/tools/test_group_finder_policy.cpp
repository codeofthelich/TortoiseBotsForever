// Standalone test of the Classic Group Finder decisions (forever/src/host/TbGroupFinderPure.h):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_group_finder_policy.cpp -o /tmp/test_group_finder_policy && /tmp/test_group_finder_policy
//
// The cases are the ones the live hooks depend on: the client's plain and shifted activity ids, the five-player dungeon
// chosen for a level (raids are never filled), the listing's own timer, the per-faction listing bound and the rule that
// lets a player join a bot-led group.
#include "forever/src/host/TbGroupFinderPure.h"

#include <cstdio>
#include <string>
#include <vector>

namespace gf = TortoiseBots::groupfinder;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main()
{
    // ---- the plan map's lowest five-player floor (the player-led start's carry-XP warning) ----
    CHECK(gf::LowestDungeonFloor(48) == 20);                 // Blackfathom Deeps
    CHECK(gf::LowestDungeonFloor(189) == 26);                // Scarlet Monastery, the Graveyard wing
    CHECK(gf::LowestDungeonFloor(309) == 0);                 // Zul'Gurub only: a raid
    CHECK(gf::LowestDungeonFloor(999999) == 0);
    CHECK(gf::LowestDungeon(48) != nullptr);
    CHECK(std::string(gf::LowestDungeon(48)->name) == "Blackfathom Deeps");
    // The map's highest mobs decide whether a player earns any kill XP in its dungeons (#1079): the cap goes only then.
    CHECK(gf::HighestDungeonCeiling(48) == 27);              // Blackfathom Deeps
    CHECK(gf::HighestDungeonCeiling(189) == 45);             // Scarlet Monastery: the Cathedral wing's top
    CHECK(gf::HighestDungeonCeiling(309) == 0);              // Zul'Gurub only: a raid
    CHECK(gf::HighestDungeonCeiling(999999) == 0);
    CHECK(gf::HighestDungeon(189) != nullptr);
    CHECK(std::string(gf::HighestDungeon(189)->name) == "Scarlet Monastery - Cathedral");
    // A bot-led listing carries every five-player dungeon in the searcher's band, so the crew fits the lowest floor there:
    // level 26 also holds The Deadmines (17) and Blackfathom Deeps (20) next to Scarlet Monastery (26); level 60's lowest
    // is Blackrock Spire (50).
    CHECK(gf::LowestInBandDungeonFloor(26) == 17);
    CHECK(gf::LowestInBandDungeonFloor(60) == 50);
    CHECK(gf::LowestInBandDungeonFloor(1) == 0);

    // ---- the activity table reads both forms the client sends ----
    CHECK(gf::FindActivity(796) != nullptr);
    CHECK(gf::FindActivity(796)->mapId == 43);
    CHECK(std::string(gf::FindActivity(796)->name) == "Wailing Caverns");
    CHECK(gf::FindListedActivity(796) == gf::FindActivity(796));
    CHECK(gf::FindListedActivity(796 << 8) == gf::FindActivity(796));
    CHECK(gf::FindListedActivity(837 << 8)->mapId == 229);
    CHECK(gf::FindListedActivity(999999) == nullptr);
    CHECK(gf::FindListedActivity(0) == nullptr);
    CHECK(gf::ListedActivityId(*gf::FindActivity(837)) == (837u << 8));

    // ---- the level band and size ----
    CHECK(gf::LevelInBand(*gf::FindActivity(796), 17));
    CHECK(gf::LevelInBand(*gf::FindActivity(796), 24));
    CHECK(!gf::LevelInBand(*gf::FindActivity(796), 16));
    CHECK(!gf::LevelInBand(*gf::FindActivity(796), 25));
    CHECK(gf::FindActivity(837)->size == 10);   // Upper Blackrock Spire is a raid
    CHECK(gf::FindActivity(836)->size == 20);   // Zul'Gurub
    CHECK(gf::FindActivity(841)->size == 40);   // Naxxramas
    CHECK(gf::FindActivity(796)->size == 5);

    // ---- the dungeon a searcher's level gets, and only five-player dungeons ----
    CHECK(gf::DungeonForLevel(18)->id == 796 || gf::DungeonForLevel(18)->id == 798);
    CHECK(gf::DungeonForLevel(24)->id == 803);   // Gnomeregan starts at 24
    CHECK(gf::DungeonForLevel(60)->size == 5);
    CHECK(gf::DungeonForLevel(60)->kind == gf::ActivityKind::Dungeon);
    CHECK(gf::DungeonForLevel(1) == nullptr);   // no activity starts below level 13
    // Every level in a band resolves to the highest band that holds it, then the lowest id.
    for (std::uint32_t level = 13; level <= 60; ++level)
    {
        gf::Activity const* activity = gf::DungeonForLevel(level);
        CHECK(activity != nullptr);
        if (activity)
        {
            CHECK(activity->kind == gf::ActivityKind::Dungeon);
            CHECK(activity->size == 5);
            CHECK(gf::LevelInBand(*activity, level));
        }
    }

    // ---- the specialization role mapping (0 tank, 1 healer, 2 damage) ----
    CHECK(gf::RoleOfSpecializationRole(0) == 0x01);
    CHECK(gf::RoleOfSpecializationRole(1) == 0x02);
    CHECK(gf::RoleOfSpecializationRole(2) == 0x04);
    CHECK(gf::RoleOfSpecializationRole(-1) == 0x04);
    CHECK(gf::kCrewRoles[0] == 0x01);
    CHECK(gf::kCrewRoles[1] == 0x02);
    CHECK(gf::kCrewRoles[2] == 0x04);
    CHECK(gf::kCrewRoles[3] == 0x04);

    // ---- the listing timer: armed on posting, fires once, cancelled on delist ----
    {
        gf::FillTimer timer;
        CHECK(!gf::TimerDue(timer));            // nothing posted
        gf::AdvanceTimer(timer, 15000);
        CHECK(!gf::TimerDue(timer));
        gf::ArmTimer(timer, 15000);
        CHECK(timer.armed);
        CHECK(!gf::TimerDue(timer));
        gf::AdvanceTimer(timer, 14999);
        CHECK(!gf::TimerDue(timer));
        gf::AdvanceTimer(timer, 1);
        CHECK(gf::TimerDue(timer));
        gf::CancelTimer(timer);
        CHECK(!gf::TimerDue(timer));
        gf::AdvanceTimer(timer, 60000);
        CHECK(!gf::TimerDue(timer));
    }

    // ---- the listing bound per faction ----
    CHECK(gf::ListingRoom(0, 2) == 2);
    CHECK(gf::ListingRoom(1, 2) == 1);
    CHECK(gf::ListingRoom(2, 2) == 0);
    CHECK(gf::ListingRoom(3, 2) == 0);
    CHECK(gf::ListingRoom(0, 0) == 0);

    // ---- a taken-over listing drops the members that left its group (#1029) ----
    {
        std::vector<int> const members = { 1, 2, 3, 4 };
        CHECK(gf::DepartedMembers(members, [](int m) { return m != 2; }) == std::vector<int>{ 2 });
        CHECK(gf::DepartedMembers(members, [](int) { return true; }).empty());
        CHECK(gf::DepartedMembers(members, [](int) { return false; }) == members);
    }

    // ---- a player may join only a live, in-band, same-faction module group with a seat ----
    {
        gf::JoinFacts facts;
        facts.moduleOwned = true;
        facts.listingLive = true;
        facts.leaderInGroup = true;
        facts.applicantOnline = true;
        facts.applicantInWorld = true;
        facts.applicantIsPlayer = true;
        facts.sameFaction = true;
        facts.applicantLevel = 20;
        facts.minLevel = 17;
        facts.maxLevel = 24;
        facts.members = 4;
        facts.size = 5;
        CHECK(gf::JoinRefusalFor(facts) == gf::JoinRefusal::None);

        struct Case { char const* what; void (*spoil)(gf::JoinFacts&); gf::JoinRefusal expected; };
        Case const bools[] =
        {
            { "not owned", [](gf::JoinFacts& f) { f.moduleOwned = false; }, gf::JoinRefusal::NotOwned },
            { "not live", [](gf::JoinFacts& f) { f.listingLive = false; }, gf::JoinRefusal::Stale },
            { "leader not in group", [](gf::JoinFacts& f) { f.leaderInGroup = false; }, gf::JoinRefusal::Stale },
            { "offline", [](gf::JoinFacts& f) { f.applicantOnline = false; }, gf::JoinRefusal::NoApplicant },
            { "not in world", [](gf::JoinFacts& f) { f.applicantInWorld = false; }, gf::JoinRefusal::NoApplicant },
            { "a bot", [](gf::JoinFacts& f) { f.applicantIsPlayer = false; }, gf::JoinRefusal::NoApplicant },
            { "already grouped", [](gf::JoinFacts& f) { f.applicantGrouped = true; }, gf::JoinRefusal::ApplicantGrouped },
            { "other faction", [](gf::JoinFacts& f) { f.sameFaction = false; }, gf::JoinRefusal::WrongFaction },
        };
        for (Case const& c : bools)
        {
            gf::JoinFacts spoiled = facts;
            c.spoil(spoiled);
            gf::JoinRefusal const got = gf::JoinRefusalFor(spoiled);
            if (got != c.expected)
                std::printf("FAIL %s: got %s\n", c.what, gf::JoinRefusalCode(got));
            ++g_checks;
            g_fail += got != c.expected;
        }

        gf::JoinFacts low = facts;
        low.applicantLevel = 16;
        CHECK(gf::JoinRefusalFor(low) == gf::JoinRefusal::OutOfLevel);
        low.applicantLevel = 25;
        CHECK(gf::JoinRefusalFor(low) == gf::JoinRefusal::OutOfLevel);
        gf::JoinFacts full = facts;
        full.members = 5;
        CHECK(gf::JoinRefusalFor(full) == gf::JoinRefusal::Full);
        // Precedence: a stranger's invite is not-owned whatever else is wrong.
        gf::JoinFacts stranger = facts;
        stranger.moduleOwned = false;
        stranger.applicantGrouped = true;
        CHECK(gf::JoinRefusalFor(stranger) == gf::JoinRefusal::NotOwned);
    }

    if (g_fail)
    {
        std::printf("%d of %d checks FAILED\n", g_fail, g_checks);
        return 1;
    }
    std::printf("test_group_finder_policy: %d checks OK\n", g_checks);
    return 0;
}
