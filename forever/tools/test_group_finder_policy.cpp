// Standalone test of the Classic Group Finder decisions (forever/src/host/TbGroupFinderPure.h):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_group_finder_policy.cpp -o /tmp/test_group_finder_policy && /tmp/test_group_finder_policy
//
// The cases are the ones the live hooks depend on: the client's plain and shifted activity ids, the five-player dungeon
// chosen for a level (raids are never filled), the listing's own timer, the per-faction listing bound, the rule that
// lets a player join a bot-led group, the retry of a release a raid match or a far transfer blocks, and the takeover /
// release state machine of a listing (every phase x event cell, and the classifiers that turn what a pass sees into an event).
#include "forever/src/host/TbGroupFinderPure.h"

#include <cstddef>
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

    // ---- a release a raid or a transfer blocks waits and is retried, never dropped ----
    {
        gf::ReleaseFacts free;
        CHECK(gf::ReleaseStepFor(free) == gf::ReleaseStep::HandBack);
        gf::ReleaseFacts inRaid;
        inRaid.raidGroup = true;   // a battleground or battlefield raid holds the bot
        CHECK(gf::ReleaseStepFor(inRaid) == gf::ReleaseStep::Wait);
        gf::ReleaseFacts inRaidOtherParty = inRaid;
        inRaidOtherParty.otherGroup = true;   // the raid is the current group, so the listing's party is not
        CHECK(gf::ReleaseStepFor(inRaidOtherParty) == gf::ReleaseStep::Wait);
        // A logged-in bot between worlds (the worldport of a battleground exit) is not a logged-out one: the pending
        // release must survive the pass that finds no player.
        gf::ReleaseFacts inTransfer;
        inTransfer.inWorld = false;
        CHECK(gf::ReleaseStepFor(inTransfer) == gf::ReleaseStep::Wait);
        gf::ReleaseFacts loggedOut;
        loggedOut.loggedIn = false;
        loggedOut.inWorld = false;
        CHECK(gf::ReleaseStepFor(loggedOut) == gf::ReleaseStep::Forget);
        gf::ReleaseFacts otherParty;
        otherParty.otherGroup = true;
        CHECK(gf::ReleaseStepFor(otherParty) == gf::ReleaseStep::Forget);
        // A commander bind changes the master without changing the party: the listing must not clear it.
        gf::ReleaseFacts otherMaster;
        otherMaster.otherMaster = true;
        CHECK(gf::ReleaseStepFor(otherMaster) == gf::ReleaseStep::Forget);
        gf::ReleaseFacts both = free;
        both.otherGroup = true;
        both.otherMaster = true;
        CHECK(gf::ReleaseStepFor(both) == gf::ReleaseStep::Forget);
    }

    // ---- a listing touches nothing (kit included) of a bot another party or master holds ----
    {
        gf::ReleaseFacts mine;
        CHECK(gf::ListingOwns(mine));
        gf::ReleaseFacts raid = mine;
        raid.raidGroup = true;     // a match holds it: still the listing's, the release waits
        CHECK(gf::ListingOwns(raid));
        gf::ReleaseFacts transfer = mine;
        transfer.inWorld = false;  // between worlds: still the listing's
        CHECK(gf::ListingOwns(transfer));
        gf::ReleaseFacts commanded = mine;
        commanded.otherMaster = true;   // a commander rebound it: nothing of its kit or movement is rewritten
        CHECK(!gf::ListingOwns(commanded));
        gf::ReleaseFacts elsewhere = mine;
        elsewhere.otherGroup = true;
        CHECK(!gf::ListingOwns(elsewhere));
    }

    // ---- a pending release the player took back is his again ----
    {
        gf::ReleaseFacts rejoined;
        rejoined.rejoined = true;
        // Back in a party the listing still tracks: reclaimed onto the roster, so the later cleanup hands it back.
        CHECK(gf::ReleaseStepFor(rejoined) == gf::ReleaseStep::Reclaim);
        gf::ReleaseFacts keptParty = rejoined;
        keptParty.partyKept = true;   // a party let go whole: nothing tracks it, so it is forgotten
        CHECK(gf::ReleaseStepFor(keptParty) == gf::ReleaseStep::Forget);
        gf::ReleaseFacts rejoinedForeignMaster = rejoined;
        rejoinedForeignMaster.otherMaster = true;   // a commander bound it elsewhere meanwhile: not ours to reclaim
        CHECK(gf::ReleaseStepFor(rejoinedForeignMaster) == gf::ReleaseStep::Forget);
        rejoined.raidGroup = true;   // still in the match: wait first, judge after
        CHECK(gf::ReleaseStepFor(rejoined) == gf::ReleaseStep::Wait);
    }

    // ---- the takeover / release state machine: one transition for every (phase, event) ----
    {
        using gf::Act;
        using gf::Event;
        using gf::Phase;
        // The expected matrix, written out cell by cell (rows: Listed, TakenOver, Ended; columns: the Event order).
        struct Cell { Phase next; Act act; };
        Event const events[] =
        {
            Event::LeaderGone, Event::LeaderInTransit, Event::MemberLost, Event::MemberInTransit, Event::PlayerInGroup,
            Event::SeatCountOff, Event::EnteredInstance, Event::ListedIntact, Event::PlayerLoggedOut, Event::PlayerInTransit,
            Event::PlayerLeftParty, Event::BotLeftParty, Event::PartyIntact, Event::PlayerApplied, Event::RelistAttempt,
            Event::FillSwitchedOff, Event::ServerShutdown,
        };
        CHECK(sizeof(events) / sizeof(events[0]) == gf::kEventCount);
        CHECK(std::size_t(Event::ServerShutdown) + 1 == gf::kEventCount);
        CHECK(std::size_t(Phase::Ended) + 1 == gf::kPhaseCount);
        Cell const K{ Phase::Listed, Act::Keep };
        Cell const Er{ Phase::Ended, Act::EndRelease };
        Cell const Ek{ Phase::Ended, Act::EndKeep };
        Cell const To{ Phase::TakenOver, Act::Takeover };
        Cell const T{ Phase::TakenOver, Act::Keep };
        Cell const Td{ Phase::TakenOver, Act::ReleaseDeparted };
        Cell const Tr{ Phase::TakenOver, Act::Refuse };
        Cell const Lr{ Phase::Listed, Act::Refuse };
        Cell const E{ Phase::Ended, Act::Keep };
        Cell const Eo{ Phase::Ended, Act::Refuse };
        Cell const matrix[3][17] =
        {
            // Listed: bots lead it. Transit and a stranger's event change nothing; a player taking it moves it to TakenOver.
            { Er, K, Er, K, To, Er, Er, K,   K, K, K, K, K,   To, Lr, Er, Er },
            // TakenOver: only the player's logout, his leaving the party or a shutdown ends it with a release; a bot that left
            // is released alone; transit and intact keep everything; the switch ends it without breaking the party up.
            { T, T, T, T, T, T, T, T,   Er, T, Er, Td, T,   Tr, T, Ek, Er },
            // Ended: nothing happens, a join is refused.
            { E, E, E, E, E, E, E, E,   E, E, E, E, E,   Eo, E, E, E },
        };
        Phase const phases[] = { Phase::Listed, Phase::TakenOver, Phase::Ended };
        for (int p = 0; p < 3; ++p)
            for (int e = 0; e < 17; ++e)
            {
                gf::Transition const got = gf::Step(phases[p], events[e]);
                if (got.next != matrix[p][e].next || got.act != matrix[p][e].act)
                    std::printf("FAIL Step(phase %d, event %d): got next %d act %d\n", p, e, int(got.next), int(got.act));
                ++g_checks;
                g_fail += got.next != matrix[p][e].next || got.act != matrix[p][e].act;
            }
        // Safety property over the whole table: only the three player-or-bot-loss events, the switch-off of a bot-led
        // listing and the shutdown ever release bots; a worldport, a battleground transfer or any stray event never does.
        for (Phase phase : phases)
            for (Event event : events)
            {
                gf::Transition const t = gf::Step(phase, event);
                bool const releases = t.act == Act::EndRelease || t.act == Act::ReleaseDeparted;
                bool const mayRelease = event == Event::LeaderGone || event == Event::MemberLost ||
                    event == Event::SeatCountOff || event == Event::EnteredInstance || event == Event::PlayerLoggedOut ||
                    event == Event::PlayerLeftParty || event == Event::BotLeftParty || event == Event::FillSwitchedOff ||
                    event == Event::ServerShutdown;
                CHECK(!releases || mayRelease);
                CHECK(!(event == Event::PlayerInTransit || event == Event::LeaderInTransit || event == Event::MemberInTransit) ||
                      (t.act == Act::Keep && t.next == phase));
                CHECK(phase != Phase::Ended || t.next == Phase::Ended);   // terminal
            }

        // Both paths into TakenOver are the same transition, and it needs the player in the world, in the listing's group and
        // leading it once the transfer was made: a fallback join that bypassed the hook never records a party it does not lead.
        CHECK(gf::Step(Phase::Listed, Event::PlayerApplied).next == gf::Step(Phase::Listed, Event::PlayerInGroup).next);
        CHECK(gf::Step(Phase::Listed, Event::PlayerApplied).act == gf::Step(Phase::Listed, Event::PlayerInGroup).act);
        CHECK(gf::Step(Phase::Listed, Event::PlayerInGroup).act == Act::Takeover);
        {
            gf::TakeoverFacts takeover;
            CHECK(gf::TakeoverMayBegin(takeover));
            gf::TakeoverFacts notLeading = takeover;
            notLeading.leads = false;
            CHECK(!gf::TakeoverMayBegin(notLeading));
            gf::TakeoverFacts elsewhere = takeover;
            elsewhere.inListingGroup = false;
            CHECK(!gf::TakeoverMayBegin(elsewhere));
            gf::TakeoverFacts betweenWorlds = takeover;
            betweenWorlds.inWorld = false;
            CHECK(!gf::TakeoverMayBegin(betweenWorlds));
        }
        // The board entry goes in the very transition that leaves Listed, for every event, and nowhere else (a leader between
        // worlds still has an entry the board shows: ending the listing then must take it down too).
        for (Event event : events)
        {
            gf::Transition const t = gf::Step(Phase::Listed, event);
            CHECK(gf::TakesBoardDown(Phase::Listed, t) == (t.next != Phase::Listed));
            CHECK(!gf::TakesBoardDown(Phase::TakenOver, gf::Step(Phase::TakenOver, event)));
            CHECK(!gf::TakesBoardDown(Phase::Ended, gf::Step(Phase::Ended, event)));
        }
        CHECK(gf::TakesBoardDown(Phase::Listed, gf::Step(Phase::Listed, Event::FillSwitchedOff)));
        CHECK(gf::TakesBoardDown(Phase::Listed, gf::Step(Phase::Listed, Event::ServerShutdown)));
        CHECK(gf::TakesBoardDown(Phase::Listed, gf::Step(Phase::Listed, Event::PlayerApplied)));
        CHECK(!gf::TakesBoardDown(Phase::Listed, gf::Step(Phase::Listed, Event::LeaderInTransit)));
        // Switching the fill off ends a taken-over party without a release: the player's party is not the switch's to break up,
        // and a bot he took back meanwhile (a kept party) is forgotten by its pending release, never handed back.
        CHECK(gf::Step(Phase::TakenOver, Event::FillSwitchedOff).act == Act::EndKeep);
        {
            gf::ReleaseFacts keptRejoin;
            keptRejoin.rejoined = true;   // in the party a switched-off listing left whole
            keptRejoin.partyKept = true;
            CHECK(gf::ReleaseStepFor(keptRejoin) == gf::ReleaseStep::Forget);
            gf::ReleaseFacts keptRejoinInTransit = keptRejoin;
            keptRejoinInTransit.inWorld = false;   // still between worlds: wait, then forget
            CHECK(gf::ReleaseStepFor(keptRejoinInTransit) == gf::ReleaseStep::Wait);
        }

        // The taken-over classifier: a player between worlds is never a player who left.
        gf::TakenFacts taken;
        CHECK(gf::ClassifyTakenOver(taken) == Event::PartyIntact);
        taken.botLeft = true;
        CHECK(gf::ClassifyTakenOver(taken) == Event::BotLeftParty);
        taken.inParty = false;
        CHECK(gf::ClassifyTakenOver(taken) == Event::PlayerLeftParty);
        taken.player = gf::Presence::Transit;   // worldport, teleport, instance change, battleground transfer
        CHECK(gf::ClassifyTakenOver(taken) == Event::PlayerInTransit);
        taken.inParty = true;
        CHECK(gf::ClassifyTakenOver(taken) == Event::PlayerInTransit);
        taken.player = gf::Presence::Gone;
        CHECK(gf::ClassifyTakenOver(taken) == Event::PlayerLoggedOut);
        CHECK(gf::PresenceOf(false, false) == gf::Presence::Gone);
        CHECK(gf::PresenceOf(true, false) == gf::Presence::Transit);
        CHECK(gf::PresenceOf(true, true) == gf::Presence::Present);

        // The bot-led classifier and its precedence.
        gf::ListedFacts listed;
        CHECK(gf::ClassifyListed(listed) == Event::ListedIntact);
        listed.inInstance = true;
        CHECK(gf::ClassifyListed(listed) == Event::EnteredInstance);
        listed.seatCountOff = true;
        CHECK(gf::ClassifyListed(listed) == Event::SeatCountOff);
        listed.memberInTransit = true;
        CHECK(gf::ClassifyListed(listed) == Event::MemberInTransit);
        listed.playerInGroup = true;
        CHECK(gf::ClassifyListed(listed) == Event::PlayerInGroup);
        listed.memberLost = true;
        CHECK(gf::ClassifyListed(listed) == Event::MemberLost);
        listed.leaderLeadsGroup = false;
        CHECK(gf::ClassifyListed(listed) == Event::LeaderGone);
        listed.leaderLeadsGroup = true;
        listed.leader = gf::Presence::Transit;
        CHECK(gf::ClassifyListed(listed) == Event::LeaderInTransit);
        listed.leader = gf::Presence::Gone;
        CHECK(gf::ClassifyListed(listed) == Event::LeaderGone);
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
