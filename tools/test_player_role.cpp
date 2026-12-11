// Standalone test of the `.bot role` word rule (forever/src/host/player/TbPlayerRolePure.h):
//   g++ -std=c++17 -Wall -Wextra -I. tools/test_player_role.cpp -o /tmp/test_player_role && /tmp/test_player_role
//
// The words are TortoiseBots' role/spec picker vocabulary. A shared word takes the bot's class (holy is a healer paladin and
// a healer priest, protection a tank warrior and a tank paladin), `bear` is the tank feral tab while `cat`/`feral` are damage,
// and a spec another class has is refused as NoSuchSpec rather than as a meaningless word.

#include "forever/src/host/player/TbPlayerRolePure.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace TortoiseBots::player;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static RoleWord Parse(unsigned classId, char const* word)
{
    return ParseRoleWord(classId, word);
}

static void TestRoleWords()
{
    for (unsigned cls : { 1u, 2u, 3u, 4u, 5u, 7u, 8u, 9u, 11u })
    {
        RoleWord const tank = Parse(cls, "tank");
        CHECK(tank.ok && !tank.isSpec && !tank.clear && tank.role == RoleBit::Tank && tank.specTab == -2);

        RoleWord const healer = Parse(cls, "healer");
        CHECK(healer.ok && !healer.isSpec && healer.role == RoleBit::Healer);
        CHECK(Parse(cls, "heal").ok && Parse(cls, "heal").role == RoleBit::Healer);

        RoleWord const dps = Parse(cls, "dps");
        CHECK(dps.ok && !dps.isSpec && dps.role == RoleBit::Dps);
    }

    for (char const* clear : { "clear", "none", "reset" })
    {
        RoleWord const word = Parse(1, clear);
        CHECK(word.ok && word.clear && word.role == RoleBit::None && word.specTab == -2);
    }

    RoleWord const upper = Parse(2, "HOLY");
    CHECK(upper.ok && upper.isSpec && upper.role == RoleBit::Healer);
}

static void TestSpecWords()
{
    // Paladin: one tab per role.
    RoleWord const palHoly = Parse(2, "holy");
    CHECK(palHoly.ok && palHoly.isSpec && palHoly.specTab == 0 && palHoly.role == RoleBit::Healer);
    RoleWord const palProt = Parse(2, "protection");
    CHECK(palProt.ok && palProt.specTab == 1 && palProt.role == RoleBit::Tank);
    CHECK(Parse(2, "prot").ok && Parse(2, "prot").role == RoleBit::Tank);
    RoleWord const palRet = Parse(2, "retribution");
    CHECK(palRet.ok && palRet.specTab == 2 && palRet.role == RoleBit::Dps);

    // Warrior: protection is the tank tab here too.
    RoleWord const warProt = Parse(1, "protection");
    CHECK(warProt.ok && warProt.specTab == 2 && warProt.role == RoleBit::Tank);
    CHECK(Parse(1, "arms").ok && Parse(1, "arms").role == RoleBit::Dps);
    CHECK(Parse(1, "fury").ok && Parse(1, "fury").specTab == 1);

    // Priest: holy and discipline heal, shadow is damage, hybrid is the mixed healer.
    CHECK(Parse(5, "holy").role == RoleBit::Healer);
    CHECK(Parse(5, "discipline").role == RoleBit::Healer);
    RoleWord const priestShadow = Parse(5, "shadow");
    CHECK(priestShadow.ok && priestShadow.specTab == 2 && priestShadow.role == RoleBit::Dps);
    RoleWord const hybrid = Parse(5, "hybrid");
    CHECK(hybrid.ok && hybrid.isSpec && hybrid.specTab == 1 && hybrid.role == RoleBit::Healer);

    // Shaman and druid restoration; shaman damage tabs.
    CHECK(Parse(7, "restoration").specTab == 2 && Parse(7, "restoration").role == RoleBit::Healer);
    CHECK(Parse(7, "resto").ok && Parse(7, "resto").role == RoleBit::Healer);
    CHECK(Parse(7, "ele").ok && Parse(7, "ele").role == RoleBit::Dps);
    CHECK(Parse(7, "enh").ok && Parse(7, "enh").role == RoleBit::Dps);

    // Druid: bear is the tank feral tab; cat and feral are damage on the same tab; a low level does not change it.
    RoleWord const bear = Parse(11, "bear");
    CHECK(bear.ok && bear.isSpec && bear.specTab == 1 && bear.role == RoleBit::Tank);
    RoleWord const cat = Parse(11, "cat");
    CHECK(cat.ok && cat.specTab == 1 && cat.role == RoleBit::Dps);
    CHECK(Parse(11, "feral").ok && Parse(11, "feral").role == RoleBit::Dps);
    CHECK(Parse(11, "restoration").role == RoleBit::Healer);
    CHECK(Parse(11, "balance").role == RoleBit::Dps);
    CHECK(Parse(11, "boomkin").ok && Parse(11, "boomkin").specTab == 0);

    // Hunter and rogue short words (TortoiseBots' own picker words).
    CHECK(Parse(3, "bm").ok && Parse(3, "bm").specTab == 0);
    CHECK(Parse(3, "mm").ok && Parse(3, "mm").specTab == 1);
    CHECK(Parse(4, "assa").ok && Parse(4, "assa").specTab == 0);
    CHECK(Parse(4, "combat").ok && Parse(4, "combat").specTab == 1);
    CHECK(Parse(4, "subtlety").ok && Parse(4, "subtlety").specTab == 2);
    CHECK(Parse(8, "frost").ok && Parse(8, "frost").role == RoleBit::Dps);
    CHECK(Parse(9, "demo").ok && Parse(9, "demo").specTab == 1);
}

static void TestRefusals()
{
    // A spec another class has is NoSuchSpec: `bear` is not a paladin word, `shadow` not a warrior word.
    CHECK(Parse(2, "bear").error == RoleWordError::NoSuchSpec);
    CHECK(Parse(1, "shadow").error == RoleWordError::NoSuchSpec);
    CHECK(Parse(7, "holy").error == RoleWordError::NoSuchSpec);   // holy exists, on paladins and priests
    CHECK(Parse(5, "bear").error == RoleWordError::NoSuchSpec);
    CHECK(Parse(2, "hybrid").error == RoleWordError::NoSuchSpec); // hybrid is the priest word

    // Not a word at all.
    CHECK(Parse(1, "banana").error == RoleWordError::BadWord);
    CHECK(Parse(1, "").error == RoleWordError::BadWord);
    CHECK(Parse(1, "auto").error == RoleWordError::BadWord);
    CHECK(Parse(1, "2").error == RoleWordError::BadWord);
    CHECK(Parse(1, "tanky").error == RoleWordError::BadWord);
    CHECK(!Parse(1, "banana").ok);
}

static void TestCoarseClassIds()
{
    // An unknown class id has no spec word; the role words still work (a real player's class is always one of the nine).
    CHECK(Parse(0, "tank").ok);
    CHECK(Parse(0, "holy").error == RoleWordError::NoSuchSpec);
    CHECK(Parse(6, "holy").error == RoleWordError::NoSuchSpec);
}

static void TestRoleSpecWordRefused()
{
    // A spec word rebuilds the kit, so it waits while a feature holds the bot's role. A bare role word and the caller's own
    // character are never refused here.
    CHECK(RoleSpecWordRefused(false, true, true));
    CHECK(!RoleSpecWordRefused(true, true, true));
    CHECK(!RoleSpecWordRefused(false, false, true));
    CHECK(!RoleSpecWordRefused(false, true, false));
}

int main()
{
    TestRoleWords();
    TestSpecWords();
    TestRefusals();
    TestCoarseClassIds();
    TestRoleSpecWordRefused();
    std::printf("test_player_role: %d checks passed\n", checks);
    return 0;
}
