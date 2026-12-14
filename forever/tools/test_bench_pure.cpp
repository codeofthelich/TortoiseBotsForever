// Standalone check for forever/src/host/cmd/TbBenchPure.h:
//   g++ -std=c++20 -O1 -Wall -Wextra -I. forever/tools/test_bench_pure.cpp -o /tmp/test_bench_pure && /tmp/test_bench_pure
#include "forever/src/host/cmd/TbBenchPure.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace bn = TortoiseBots::bench;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main()
{
    // JudgeBench: running until duration elapses, bot death or unexpected target death.
    CHECK(bn::JudgeBench(false, 1, 0, 60000) == bn::Outcome::Running);
    CHECK(bn::JudgeBench(false, 1, 59999, 60000) == bn::Outcome::Running);
    CHECK(bn::JudgeBench(false, 1, 60000, 60000) == bn::Outcome::Done);
    CHECK(bn::JudgeBench(true, 1, 1000, 60000) == bn::Outcome::Died);
    CHECK(bn::JudgeBench(true, 0, 1000, 60000) == bn::Outcome::Died);
    CHECK(bn::JudgeBench(false, 0, 1000, 60000) == bn::Outcome::Won);
    CHECK(std::strcmp(bn::OutcomeName(bn::Outcome::Done), "done") == 0);

    // Boss armour scales cleanly to 3731 at level 63.
    CHECK(bn::BossArmorForLevel(63) == 3731);
    CHECK(bn::BossArmorForLevel(60) == 3553);
    CHECK(bn::BossArmorForLevel(1) >= 1);
    CHECK(bn::BossArmorForLevel(0) == 1);

    // Unkillable dummy guard: stays under 100% HP and never dies, even from an oversized hit.
    {
        auto normal = bn::ResolveUnkillableHit(9000000, 10000000, 1500);
        CHECK(!normal.setHealth);
        CHECK(normal.clampedDamage == 1500);

        // Hit that drops below 20% HP restores to 90% and keeps damage intact if < 90% max HP.
        auto low = bn::ResolveUnkillableHit(2100000, 10000000, 200000);
        CHECK(low.setHealth);
        CHECK(low.newHealth == 9000000);
        CHECK(low.clampedDamage == 200000);

        // Lethal hit larger than 90% of max HP restores to 90% and clamps damage to restoreHp - 1.
        auto giant = bn::ResolveUnkillableHit(500, 1000, 5000);
        CHECK(giant.setHealth);
        CHECK(giant.newHealth == 900);
        CHECK(giant.clampedDamage == 899);

        // Degenerate 1-HP creature never dies either.
        auto one = bn::ResolveUnkillableHit(1, 1, 50);
        CHECK(one.setHealth && one.newHealth == 1 && one.clampedDamage == 0);
    }

    // Tally accumulation: casts, hits, crits, misses, pet separation, mana spent/regen, sorting.
    {
        bn::BenchTally tally;
        tally.BeginMana(5000);
        tally.RecordCast(116, "Frostbolt");
        tally.RecordDamage(116, "Frostbolt", 600, false, false);
        tally.SampleMana(4700); // spent 300
        tally.RecordCast(116, "Frostbolt");
        tally.RecordDamage(116, "Frostbolt", 900, false, true);
        tally.SampleMana(4780); // regen 80
        tally.RecordCast(2136, "Fire Blast");
        tally.RecordMiss(2136, "Fire Blast");
        tally.SampleMana(4480); // spent 300 more -> total spent 600, regen 80
        tally.RecordDamage(0, "", 120, false, false); // melee / wand unattributed
        tally.RecordCast(3110, "Firebolt", true);
        tally.RecordDamage(3110, "Firebolt", 400, true, false);
        tally.SampleMana(4520); // regen 40 more -> total regen 120

        CHECK(tally.TotalCasts() == 4);
        CHECK(tally.TotalHits() == 4);
        CHECK(tally.TotalCrits() == 1);
        CHECK(tally.TotalMisses() == 1);
        CHECK(tally.TotalDamage() == 2020);
        CHECK(tally.PetDamage() == 400);
        CHECK(tally.BotDamage() == 1620);
        CHECK(tally.ManaStart() == 5000);
        CHECK(tally.ManaEnd() == 4520);
        CHECK(tally.ManaSpent() == 600);
        CHECK(tally.ManaRegen() == 120);
        CHECK(tally.ManaStart() - tally.ManaSpent() + tally.ManaRegen() == tally.ManaEnd());

        std::vector<bn::SpellRow> const rows = tally.SortedRows();
        CHECK(rows.size() == 4);
        CHECK(rows[0].spellId == 116 && rows[0].damage == 1500 && rows[0].casts == 2 && rows[0].hits == 2 && rows[0].crits == 1);
        CHECK(rows[1].spellId == 3110 && rows[1].isPet && rows[1].damage == 400);
        CHECK(rows[2].spellId == 0 && rows[2].name == "melee" && rows[2].damage == 120);
        CHECK(rows[3].spellId == 2136 && rows[3].damage == 0 && rows[3].misses == 1);

        bn::ResultMeta meta;
        meta.botName = "Kaelbot";
        meta.classId = 8;
        meta.level = 60;
        meta.entry = 177469;
        meta.mobName = "Boss Dummy";
        meta.mobLevel = 63;
        meta.armor = 3731;
        meta.fightBack = false;
        meta.outcome = bn::Outcome::Done;
        meta.secs = 10.0;
        meta.pet = true;
        meta.kit = "frost,ranged";
        meta.slot = 0;

        std::string const resLine = bn::FormatResultLine(meta, tally);
        CHECK(resLine.rfind("[BENCH] result ", 0) == 0);
        CHECK(resLine.find(" bot=Kaelbot ") != std::string::npos);
        CHECK(resLine.find(" mob=Boss_Dummy ") != std::string::npos);
        CHECK(resLine.find(" armor=3731 ") != std::string::npos);
        CHECK(resLine.find(" dmg=2020 ") != std::string::npos);
        CHECK(resLine.find(" dps=202.0 ") != std::string::npos);
        CHECK(resLine.find(" petdmg=400 ") != std::string::npos);
        CHECK(resLine.find(" mana_spent=600 ") != std::string::npos);
        CHECK(resLine.find(" mana_regen=120 ") != std::string::npos);
        CHECK(resLine.find(" spells=4 ") != std::string::npos);

        std::string const spLine = bn::FormatSpellLine(meta.botName, rows[0], meta.secs, tally.TotalDamage());
        CHECK(spLine.rfind("[BENCH] spell ", 0) == 0);
        CHECK(spLine.find(" spell=116 ") != std::string::npos);
        CHECK(spLine.find(" name=Frostbolt ") != std::string::npos);
        CHECK(spLine.find(" casts=2 hits=2 crits=1 misses=0 dmg=1500 dps=150.0 share=74.3") != std::string::npos);

        std::string const chat = bn::FormatChatSummary(meta, tally);
        CHECK(chat.find("2020 dmg (202.0 dps)") != std::string::npos);
        CHECK(chat.find("Frostbolt 74.3%") != std::string::npos);
    }

    // Zero duration / zero damage must not divide by zero.
    {
        bn::BenchTally empty;
        bn::ResultMeta meta;
        meta.botName = "Emptybot";
        meta.mobName = "Dummy";
        meta.secs = 0.0;
        std::string const resLine = bn::FormatResultLine(meta, empty);
        CHECK(resLine.find(" dps=0.0 ") != std::string::npos);
        bn::SpellRow zeroRow;
        zeroRow.spellId = 133;
        zeroRow.name = "Fireball";
        std::string const spLine = bn::FormatSpellLine("Emptybot", zeroRow, 0.0, 0);
        CHECK(spLine.find(" dps=0.0 share=0.0") != std::string::npos);
    }

    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
