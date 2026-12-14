// Standalone test of the PURE half of `.tb gearup` (forever/src/host/cmd/TbGearupPure.h):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_gearup_pure.cpp -o /tmp/test_gearup_pure && /tmp/test_gearup_pure
//
// It pins the four choices the command makes without a server: the role stat weights, the class/level proficiency gate, the blue-before-
// green quality order and the item-id tie-break, and the level cap (stored and derived required level).
#include "ai/playerbot/policy/world/PoolRegistryPolicy.h"
#include "forever/src/host/cmd/TbGearupPure.h"

#include <cstdio>
#include <string>
#include <vector>

namespace g = TortoiseBots::gearup;
namespace w = TortoiseBots::world;

namespace
{
int g_checks = 0;
int g_fail = 0;

#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

// The core's values, kept local so this test stays a one-header build.
constexpr uint8_t kArmor = 4;
constexpr uint8_t kCloth = 1, kLeather = 2, kMail = 3, kPlate = 4, kShield = 6;
constexpr uint8_t kChest = 5, kMainHand = 15, kOffhand = 16;
constexpr uint8_t kInvShield = 14, kInvHoldable = 23, kInvOneHand = 13, kInvTwoHand = 17;
constexpr uint8_t kWeapon = 2, kSword = 7, kFist = 13, kDagger = 15;

g::Candidate Make(uint32_t id, uint8_t quality, uint16_t ilvl, uint8_t required, uint8_t invType,
                  uint8_t itemClass, uint8_t subClass, int32_t score = 0)
{
    g::Candidate c;
    c.itemId = id;
    c.quality = quality;
    c.itemLevel = ilvl;
    c.requiredLevel = required;
    c.inventoryType = invType;
    c.itemClass = itemClass;
    c.subClass = subClass;
    c.score = score;
    return c;
}

g::Context Slot(uint8_t playerClass, g::Role role, uint32_t level, uint8_t slot, bool dual = false, bool twoHand = false,
                int specTab = -1)
{
    g::Context c;
    c.playerClass = playerClass;
    c.role = role;
    c.specTab = specTab;
    c.level = level;
    c.slot = slot;
    c.canDualWield = dual;
    c.mainHandIsTwoHanded = twoHand;
    return c;
}

void TestRoleWeights()
{
    g::ItemFacts stamina;
    stamina.Add(g::StatStamina, 20);
    g::ItemFacts intellect;
    intellect.Add(g::StatIntellect, 20);
    g::ItemFacts spirit;
    spirit.Add(g::StatSpirit, 20);
    g::ItemFacts strength;
    strength.Add(g::StatStrength, 20);
    g::ItemFacts spellPower;
    spellPower.Add(g::StatSpellPower, 20);
    g::ItemFacts defence;
    defence.Add(g::StatDefense, 20);

    // Tank: stamina and defence beat a damage stat.
    CHECK(g::ScoreItem(stamina, g::Role::Tank) > g::ScoreItem(strength, g::Role::Tank));
    CHECK(g::ScoreItem(defence, g::Role::Tank) > g::ScoreItem(strength, g::Role::Tank));
    // Healer: intellect and spirit, not strength.
    CHECK(g::ScoreItem(intellect, g::Role::Healer) > g::ScoreItem(stamina, g::Role::Healer));
    CHECK(g::ScoreItem(spirit, g::Role::Healer) > 0);
    CHECK(g::ScoreItem(strength, g::Role::Healer) == 0);
    // Melee: strength beats intellect.
    CHECK(g::ScoreItem(strength, g::Role::Melee) > g::ScoreItem(intellect, g::Role::Melee));
    // Caster: spell power beats strength.
    CHECK(g::ScoreItem(spellPower, g::Role::Caster) > g::ScoreItem(strength, g::Role::Caster));

    // Armour is the tank's own weight and nothing for the others.
    g::ItemFacts armour;
    armour.armour = 300;
    CHECK(g::ScoreItem(armour, g::Role::Tank) > 0);
    CHECK(g::ScoreItem(armour, g::Role::Caster) == 0);
}

void TestQualityAndDeterminism()
{
    // A blue beats a green even when the green carries the heavier stat line.
    {
        std::vector<g::Candidate> pool = {
            Make(1200, g::kQualityRare, 60, 55, kChest, kArmor, kPlate, 50),
            Make(1100, g::kQualityUncommon, 60, 55, kChest, kArmor, kPlate, 99),
        };
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Melee, 60, 4)) == 1200);
    }
    // Two equal blues: the lower id wins, whatever the pool order.
    {
        std::vector<g::Candidate> pool = {
            Make(1300, g::kQualityRare, 60, 55, kChest, kArmor, kPlate, 30),
            Make(1250, g::kQualityRare, 60, 55, kChest, kArmor, kPlate, 30),
        };
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Melee, 60, 4)) == 1250);
        std::swap(pool[0], pool[1]);
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Melee, 60, 4)) == 1250);
    }
    // A white or epic piece is not drawn at all, even if it scores highest.
    {
        std::vector<g::Candidate> pool = {
            Make(1400, 1, 60, 55, kChest, kArmor, kPlate, 999),
            Make(1401, 4, 60, 55, kChest, kArmor, kPlate, 999),
            Make(1402, g::kQualityUncommon, 60, 55, kChest, kArmor, kPlate, 1),
        };
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Melee, 60, 4)) == 1402);
    }
}

void TestWeaponChoice()
{
    // A level-38 melee: two stat-less equal-quality weapons score alike, so the higher item level wins and never the lower id.
    {
        std::vector<g::Candidate> pool = {
            Make(1001, g::kQualityRare, 26, 30, kInvOneHand, kWeapon, kSword),
            Make(1002, g::kQualityRare, 40, 38, kInvOneHand, kWeapon, kSword),
        };
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Melee, 38, kMainHand)) == 1002);
        std::swap(pool[0], pool[1]);
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Melee, 38, kMainHand)) == 1002);
    }
    // A stat-less weapon still carries its damage: the higher DPS scores higher for every role that wields one.
    {
        g::ItemFacts slow;
        slow.weaponDps = 20;
        g::ItemFacts fast;
        fast.weaponDps = 28;
        CHECK(g::ScoreItem(fast, g::Role::Melee) > g::ScoreItem(slow, g::Role::Melee));
        CHECK(g::ScoreItem(fast, g::Role::Tank) > g::ScoreItem(slow, g::Role::Tank));
        CHECK(g::ScoreItem(fast, g::Role::Caster) > g::ScoreItem(slow, g::Role::Caster));
    }
    // A weapon's DPS does not drown the stat line of a heavier piece.
    {
        g::ItemFacts statted;
        statted.weaponDps = 18;
        statted.Add(g::StatStrength, 12);
        g::ItemFacts bare;
        bare.weaponDps = 22;
        CHECK(g::ScoreItem(statted, g::Role::Melee) > g::ScoreItem(bare, g::Role::Melee));
    }
    // Equal quality, score and item level: the lower id still breaks the tie.
    {
        std::vector<g::Candidate> pool = {
            Make(1102, g::kQualityRare, 40, 38, kInvOneHand, kWeapon, kSword),
            Make(1101, g::kQualityRare, 40, 38, kInvOneHand, kWeapon, kSword),
        };
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Melee, 38, kMainHand)) == 1101);
    }
}

// Assassination and Subtlety need a dagger in each hand (Mutilate, Backstab, Ambush); a higher-scoring fist or sword is not a candidate
// for them. Combat keeps the one-handers its proficiency allows.
void TestRogueDaggerSpecs()
{
    for (int tab : { 0, 2 })
    {
        std::vector<g::Candidate> pool = {
            Make(1700, g::kQualityRare, 60, 55, kInvOneHand, kWeapon, kFist, 500),
            Make(1701, g::kQualityRare, 60, 55, kInvOneHand, kWeapon, kDagger, 100),
        };
        CHECK(g::ChooseBest(pool, Slot(4, g::Role::Melee, 60, kMainHand, true, false, tab)) == 1701);
        CHECK(g::ChooseBest(pool, Slot(4, g::Role::Melee, 60, kOffhand, true, false, tab)) == 1701);
    }
    {
        std::vector<g::Candidate> pool = {
            Make(1702, g::kQualityRare, 60, 55, kInvOneHand, kWeapon, kFist, 500),
            Make(1703, g::kQualityRare, 60, 55, kInvOneHand, kWeapon, kDagger, 100),
        };
        CHECK(g::ChooseBest(pool, Slot(4, g::Role::Melee, 60, kMainHand, true, false, 1)) == 1702);
        CHECK(g::ChooseBest(pool, Slot(4, g::Role::Melee, 60, kOffhand, true, false, 1)) == 1702);
    }
}

void TestOffhandRoom()
{
    // Only a two-hander onto the main hand moves the worn off hand, and only when Titan Grip cannot keep the pair.
    CHECK(g::OffhandMovesForSwap(kMainHand, kInvTwoHand, false));
    CHECK(!g::OffhandMovesForSwap(kMainHand, kInvTwoHand, true));
    CHECK(!g::OffhandMovesForSwap(kOffhand, kInvTwoHand, false));
    CHECK(!g::OffhandMovesForSwap(kMainHand, kInvOneHand, false));
    CHECK(!g::OffhandMovesForSwap(kMainHand, kInvShield, false));
}

void TestSlotReservation()
{
    std::vector<uint32_t> picked;
    g::ReserveSlot(2400, picked);
    g::ReserveSlot(2400, picked);   // a kept slot reserves its piece once
    g::ReserveSlot(0, picked);      // no piece, nothing reserved
    g::ReserveSlot(2401, picked);
    CHECK(picked.size() == 2);
    CHECK(picked[0] == 2400 && picked[1] == 2401);
}

void TestPairedSlots()
{
    CHECK(g::PairedSlot(10) == 11);   // FINGER1 <-> FINGER2
    CHECK(g::PairedSlot(11) == 10);
    CHECK(g::PairedSlot(12) == 13);   // TRINKET1 <-> TRINKET2
    CHECK(g::PairedSlot(13) == 12);
    CHECK(g::PairedSlot(15) == 255);  // not a pair

    // The piece worn in the other finger slot is not granted again, unless both slots already hold it.
    CHECK(g::DuplicatesPairedSlot(3000, 3001, 3000));
    CHECK(!g::DuplicatesPairedSlot(3000, 3000, 3000));
    CHECK(!g::DuplicatesPairedSlot(3000, 3001, 3002));
    CHECK(!g::DuplicatesPairedSlot(0, 0, 0));
}

void TestImplicitCasterPower()
{
    g::ItemFacts bare;
    g::ItemFacts healing;
    healing.spellHealing = 100;
    g::ItemFacts spellPower;
    spellPower.spellPower = 100;
    g::ItemFacts spellDamage;
    spellDamage.spellDamage = 100;

    // A weapon flagged with implicit healing, spell power or spell damage is worth its tooltip line.
    CHECK(g::ScoreItem(healing, g::Role::Healer) > g::ScoreItem(bare, g::Role::Healer));
    CHECK(g::ScoreItem(spellPower, g::Role::Healer) > g::ScoreItem(bare, g::Role::Healer));
    CHECK(g::ScoreItem(spellPower, g::Role::Caster) > g::ScoreItem(bare, g::Role::Caster));
    CHECK(g::ScoreItem(spellDamage, g::Role::Caster) > g::ScoreItem(bare, g::Role::Caster));
}

void TestImprovementBeforeQuality()
{
    // A worn piece at 80: the uncommon 90 improves it, the rare 70 does not. Rare-first alone would pick the rare and then keep
    // the worn piece, hiding the uncommon upgrade on every rerun.
    std::vector<g::Candidate> pool = {
        Make(1200, g::kQualityRare, 40, 38, kChest, kArmor, kMail, 70),
        Make(1201, g::kQualityUncommon, 40, 38, kChest, kArmor, kMail, 90),
    };
    g::Candidate worn = Make(1100, g::kQualityUncommon, 38, 36, kChest, kArmor, kMail, 80);
    g::Context ctx = Slot(1, g::Role::Melee, 38, 4);
    CHECK(g::ChooseBest(pool, ctx) == 1200);                     // an empty slot still prefers the rare
    CHECK(g::ChooseBest(pool, ctx, &worn) == 1201);              // replacing looks for an improvement first
    // Equal score, higher item level still improves the worn piece.
    g::Candidate higher = Make(1202, g::kQualityUncommon, 42, 38, kChest, kArmor, kMail, 80);
    std::vector<g::Candidate> level = { higher };
    CHECK(g::ChooseBest(level, ctx, &worn) == 1202);
    // Nothing better than the worn piece: no candidate.
    std::vector<g::Candidate> worse = { Make(1203, g::kQualityRare, 36, 30, kChest, kArmor, kMail, 79) };
    CHECK(g::ChooseBest(worse, ctx, &worn) == 0);
}

void TestTwoHandBeatsPair()
{
    // A two-hander must beat the worn main hand and the worn off hand together unless replace asks for the best set.
    CHECK(g::TwoHandBeatsPair(120, 60, 40));
    CHECK(!g::TwoHandBeatsPair(100, 60, 40));
    CHECK(!g::TwoHandBeatsPair(99, 60, 40));
    CHECK(g::TwoHandBeatsPair(61, 0, 60));
}

void TestReplacementRule()
{
    g::Candidate worn = Make(1700, g::kQualityRare, 40, 55, kChest, kArmor, kPlate, 50);
    g::Candidate same = Make(1600, g::kQualityRare, 40, 55, kChest, kArmor, kPlate, 50);
    CHECK(!g::Replaces(same, worn));   // equal piece stays even when its id is lower

    g::Candidate better = Make(1601, g::kQualityRare, 40, 55, kChest, kArmor, kPlate, 51);
    CHECK(g::Replaces(better, worn));

    // Quality alone no longer decides: the worn high-level green keeps its slot against a low-level blue with the same score.
    g::Candidate wornGreen = Make(1602, g::kQualityUncommon, 45, 55, kChest, kArmor, kPlate, 60);
    g::Candidate blueLow = Make(1603, g::kQualityRare, 30, 25, kChest, kArmor, kPlate, 60);
    CHECK(!g::Replaces(blueLow, wornGreen));
    // Same score, higher item level: replaced, whatever the quality.
    g::Candidate greenHigh = Make(1604, g::kQualityUncommon, 50, 55, kChest, kArmor, kPlate, 50);
    CHECK(g::Replaces(greenHigh, worn));
    // A heavier score still wins over a higher item level.
    g::Candidate blueHeavy = Make(1605, g::kQualityRare, 38, 55, kChest, kArmor, kPlate, 61);
    CHECK(g::Replaces(blueHeavy, wornGreen));
    // Lower score and lower item level: the worn piece stays.
    g::Candidate blueLight = Make(1606, g::kQualityRare, 30, 25, kChest, kArmor, kPlate, 59);
    CHECK(!g::Replaces(blueLight, wornGreen));
}

// What `replace` may still grant: with a worn piece the ranking holds the worn piece and every weaker piece after the improvements,
// so only the improvements may be attempted. The sequence that lost a better worn piece: the best piece A is refused by the core,
// the worn unique piece W is next (it can never be granted again), a worse piece B follows; only A may be attempted, so the worn
// piece is never displaced for B.
void TestReplaceNeverGrantsPastTheWornPiece()
{
    g::Candidate worn = Make(1800, g::kQualityRare, 40, 55, kChest, kArmor, kPlate, 100);
    g::Candidate best = Make(1801, g::kQualityRare, 41, 55, kChest, kArmor, kPlate, 150);
    g::Candidate worse = Make(1802, g::kQualityUncommon, 35, 30, kChest, kArmor, kPlate, 40);
    std::vector<g::Candidate> attempts = { best, worn, worse };
    std::vector<g::Candidate> grantable = g::GrantableAttempts(attempts, &worn);
    CHECK(grantable.size() == 1);
    CHECK(grantable[0].itemId == 1801);

    // An empty slot grants down the whole list, and an equal piece never churns the worn one.
    g::Candidate same = Make(1803, g::kQualityRare, 40, 55, kChest, kArmor, kPlate, 100);
    CHECK(g::GrantableAttempts({ best, same }, nullptr).size() == 2);
    CHECK(g::GrantableAttempts({ same }, &worn).empty());
}

void TestProficiency()
{
    // A mage wears cloth only: the plate piece never wins, however heavy its stats.
    {
        std::vector<g::Candidate> pool = {
            Make(1500, g::kQualityRare, 60, 55, kChest, kArmor, kPlate, 900),
            Make(1501, g::kQualityRare, 60, 55, kChest, kArmor, kCloth, 10),
        };
        CHECK(g::ChooseBest(pool, Slot(8, g::Role::Caster, 60, 4)) == 1501);
    }
    // A warrior wears mail below 40 and plate from 40.
    {
        std::vector<g::Candidate> low = {
            Make(1510, g::kQualityRare, 12, 10, kChest, kArmor, kPlate, 900),
            Make(1511, g::kQualityRare, 12, 10, kChest, kArmor, kMail, 10),
        };
        CHECK(g::ChooseBest(low, Slot(1, g::Role::Melee, 10, 4)) == 1511);
        std::vector<g::Candidate> high = {
            Make(1510, g::kQualityRare, 30, 35, kChest, kArmor, kPlate, 900),
            Make(1511, g::kQualityRare, 30, 35, kChest, kArmor, kMail, 10),
        };
        CHECK(g::ChooseBest(high, Slot(1, g::Role::Melee, 40, 4)) == 1510);
    }
    // A tank warrior takes the shield; a mage cannot use one.
    {
        std::vector<g::Candidate> pool = {
            Make(1520, g::kQualityRare, 60, 55, kInvShield, kArmor, kShield, 10),
            Make(1521, g::kQualityRare, 60, 55, kInvHoldable, kArmor, 0, 900),
        };
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Tank, 60, kOffhand)) == 1520);
        std::vector<g::Candidate> shieldOnly = { Make(1520, g::kQualityRare, 60, 55, kInvShield, kArmor, kShield, 10) };
        CHECK(g::ChooseBest(shieldOnly, Slot(8, g::Role::Caster, 60, kOffhand)) == 0);
    }
    // A two-hander in the main hand leaves no off-hand pick.
    {
        std::vector<g::Candidate> pool = { Make(1530, g::kQualityRare, 60, 55, kInvShield, kArmor, kShield, 10) };
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Tank, 60, kOffhand, false, true)) == 0);
    }
}

void TestArmorFallback()
{
    // The test kit fills a slot from a lower armour type its class can still wear, but only when the spec's own type has no piece.
    g::Candidate clothShoulders = Make(1600, g::kQualityRare, 15, 9, 3, kArmor, kCloth);
    g::Context feralShoulders = Slot(11, g::Role::Tank, 10, 2);
    CHECK(!g::Eligible(clothShoulders, feralShoulders));
    CHECK(g::Eligible(clothShoulders, feralShoulders, true));
    // A priest's own type is cloth: no fallback needed, and leather never passes even with the fallback.
    CHECK(g::Eligible(clothShoulders, Slot(5, g::Role::Healer, 10, 2)));
    g::Candidate leatherShoulders = Make(1601, g::kQualityRare, 15, 9, 3, kArmor, kLeather);
    CHECK(!g::Eligible(leatherShoulders, Slot(5, g::Role::Healer, 10, 2), true));

    // A warrior falls back to cloth and leather below 40, and plate only once the level earns it.
    g::Candidate clothChest = Make(1610, g::kQualityRare, 12, 10, kChest, kArmor, kCloth);
    CHECK(!g::Eligible(clothChest, Slot(1, g::Role::Tank, 10, 4)));
    CHECK(g::Eligible(clothChest, Slot(1, g::Role::Tank, 10, 4), true));
    g::Candidate plateChest = Make(1611, g::kQualityRare, 30, 35, kChest, kArmor, kPlate);
    CHECK(!g::Eligible(plateChest, Slot(1, g::Role::Melee, 39, 4), true));
    CHECK(g::Eligible(plateChest, Slot(1, g::Role::Melee, 40, 4), true));
}

void TestLevelCap()
{
    // At level 10 the rare that needs 30 loses to the green that needs 10.
    {
        std::vector<g::Candidate> low = {
            Make(1600, g::kQualityRare, 12, 30, kChest, kArmor, kMail, 900),
            Make(1601, g::kQualityUncommon, 12, 10, kChest, kArmor, kMail, 1),
        };
        CHECK(g::ChooseBest(low, Slot(1, g::Role::Melee, 10, 4)) == 1601);
        std::vector<g::Candidate> high = {
            Make(1600, g::kQualityRare, 20, 30, kChest, kArmor, kMail, 900),
            Make(1601, g::kQualityUncommon, 20, 10, kChest, kArmor, kMail, 1),
        };
        CHECK(g::ChooseBest(high, Slot(1, g::Role::Melee, 30, 4)) == 1600);
    }
    // A missing stored requirement is derived from the item level (ilvl - 5): ilvl 16 needs 11, so level 10 may not wear it.
    {
        std::vector<g::Candidate> pool = {
            Make(1610, g::kQualityRare, 16, 0, kChest, kArmor, kMail, 900),
            Make(1611, g::kQualityUncommon, 12, 0, kChest, kArmor, kMail, 1),
        };
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Melee, 10, 4)) == 1611);
        CHECK(g::ChooseBest(pool, Slot(1, g::Role::Melee, 11, 4)) == 1610);
    }
}

void TestWords()
{
    g::Role role = g::Role::None;
    CHECK(g::ParseRole("TANK", role) && role == g::Role::Tank);
    CHECK(g::ParseRole("heal", role) && role == g::Role::Healer);
    CHECK(g::ParseRole("dps", role) && role == g::Role::Dps);   // resolved per class by ResolveRole (TestRoleWordsPerClass)
    CHECK(g::ParseRole("spell", role) && role == g::Role::Caster);
    CHECK(!g::ParseRole("party", role));
    CHECK(g::DefaultRole(8) == g::Role::Caster);
    CHECK(g::DefaultRole(1) == g::Role::Melee);
    CHECK(g::SpecForRole(1, g::Role::Tank) == "prot");
    CHECK(g::SpecForRole(5, g::Role::Caster) == "shadow");
    CHECK(g::SpecForRole(11, g::Role::Tank) == "feraltank");
    CHECK(g::SpecForRole(7, g::Role::Tank) == "shamantank");
    CHECK(g::SpecForRole(4, g::Role::Melee) == "combat");          // no talents: the class reading
    CHECK(g::SpecForRole(4, g::Role::Melee, 0) == "assas");
    CHECK(g::SpecForRole(4, g::Role::Melee, 1) == "combat");
    CHECK(g::SpecForRole(4, g::Role::Melee, 2) == "subtle");
    CHECK(std::string(g::RoleName(g::Role::Healer)) == "healer");
}

// `.tb gearup ... replace` destroys the piece its swap put in the bags, on a test or run bot only, and only when the character's account is a
// pool or test account (the `.tb create` rule, world::CreateAccountAllowed, read here for real). A plain upgrade keeps the piece it displaces,
// the sender's own character keeps its gear, a real player's bot (an owner's alt, a hire, a claim) keeps its gear, a quest item is never
// destroyed, and a character on any other account keeps its gear: `.tb login` takes any account, so a GM's login of a real player's alt is a
// host bot on that account. Soulbound is not a fact here: a soulbound piece on a test bot is destroyed too.
void TestReplacedPieceDestroy()
{
    CHECK(g::DestroysReplacedPiece(true, true, false, false, false, w::CreateAccountAllowed("TBPOOL0001", "")));
    CHECK(g::DestroysReplacedPiece(true, true, false, false, false, w::CreateAccountAllowed("tbtest1", "TBTEST1, TBTEST2")));
    CHECK(!g::DestroysReplacedPiece(true, true, false, false, false, w::CreateAccountAllowed("RealPlayer", "TBTEST1, TBTEST2")));
    CHECK(!g::DestroysReplacedPiece(true, true, false, false, false, w::CreateAccountAllowed("", "TBTEST1")));
    bool const allowed = w::CreateAccountAllowed("TBPOOL0001", "");
    CHECK(!g::DestroysReplacedPiece(false, true, false, false, false, allowed));
    CHECK(!g::DestroysReplacedPiece(true, false, false, false, false, allowed));
    CHECK(!g::DestroysReplacedPiece(true, true, true, false, false, allowed));
    CHECK(!g::DestroysReplacedPiece(true, true, false, true, false, allowed));
    CHECK(!g::DestroysReplacedPiece(true, true, false, false, true, allowed));
}

// ---- the gear audit (12-08): role words, agility/ranged weights, caster hit/crit as 31/32, school damage, talent-tree role, armour type ----

// The spec tab the combat kit would read for a bot with these points: the tab with the most (the lower one on a tie), -1 with none.
int Tabs(int32_t a, int32_t b, int32_t c)
{
    if (a <= 0 && b <= 0 && c <= 0)
        return -1;
    int best = 0;
    int32_t const points[3] = { a, b, c };
    for (int i = 1; i < 3; ++i)
        if (points[i] > points[best])
            best = i;
    return best;
}

g::Role Resolve(uint8_t playerClass, char const* word, int talents = -1, g::Role forced = g::Role::None)
{
    g::Role asked = g::Role::None;
    if (word && *word)
        CHECK(g::ParseRole(word, asked));
    return g::ResolveRole(playerClass, asked, forced, talents);
}

// A: `dps` is the class's own damage role, not melee for everyone; `ranged` is a hunter's kit; the explicit words stay explicit.
void TestRoleWordsPerClass()
{
    g::Role parsed = g::Role::None;
    CHECK(g::ParseRole("DPS", parsed) && parsed == g::Role::Dps);
    CHECK(g::ParseRole("ranged", parsed) && parsed == g::Role::Ranged);
    CHECK(g::ParseRole("melee", parsed) && parsed == g::Role::Melee);
    CHECK(g::ParseRole("caster", parsed) && parsed == g::Role::Caster);

    CHECK(Resolve(8, "dps") == g::Role::Caster);          // mage
    CHECK(Resolve(9, "dps") == g::Role::Caster);          // warlock
    CHECK(Resolve(5, "dps", Tabs(0, 0, 31)) == g::Role::Caster);   // shadow priest
    CHECK(Resolve(5, "dps", Tabs(31, 0, 0)) == g::Role::Caster);   // a disc priest told dps still gets the damage kit
    CHECK(Resolve(11, "dps", Tabs(31, 0, 0)) == g::Role::Caster);  // balance
    CHECK(Resolve(7, "dps", Tabs(31, 0, 0)) == g::Role::Caster);   // elemental
    CHECK(Resolve(1, "dps") == g::Role::Melee);           // warrior
    CHECK(Resolve(4, "dps") == g::Role::Melee);           // rogue
    CHECK(Resolve(2, "dps", Tabs(0, 0, 31)) == g::Role::Melee);    // retribution
    CHECK(Resolve(2, "dps", Tabs(31, 0, 0)) == g::Role::Melee);    // a holy paladin told dps: the class default
    CHECK(Resolve(7, "dps", Tabs(0, 31, 0)) == g::Role::Melee);    // enhancement
    CHECK(Resolve(11, "dps", Tabs(0, 31, 0)) == g::Role::Melee);   // feral
    CHECK(Resolve(3, "dps") == g::Role::Ranged);          // hunter
    CHECK(Resolve(3, "ranged") == g::Role::Ranged);
    CHECK(Resolve(8, "ranged") == g::Role::Caster);       // the old reading for every non-hunter
    CHECK(Resolve(3, "caster") == g::Role::Caster);       // explicit stays explicit
    CHECK(Resolve(8, "melee") == g::Role::Melee);
    CHECK(Resolve(8, "tank") == g::Role::Tank);
    CHECK(Resolve(5, "heal", Tabs(0, 0, 31)) == g::Role::Healer);
}

// 5: with no word the forced tank/healer role, then the talent tree with the most points, then the class default.
void TestRoleFromTalents()
{
    // Tank only from an order or the druid bear kit: the glue passes the order (ChatHelper.h BOT_ROLE_*) and whether the combat factory plays
    // the bot as a bear, never a shield or the group's substitute tank. An unordered warrior with a starter shield gears as dps.
    CHECK(g::OrderedRoleFor(0, false) == g::Role::None);
    CHECK(g::OrderedRoleFor(1, false) == g::Role::Tank);
    CHECK(g::OrderedRoleFor(2, false) == g::Role::Healer);
    CHECK(g::OrderedRoleFor(4, false) == g::Role::Dps);
    CHECK(g::OrderedRoleFor(0, true) == g::Role::Tank);       // a level 10-19 feral without Cat Form, in caster form
    CHECK(g::OrderedRoleFor(2, true) == g::Role::Healer);     // an order outranks the kit
    // A hired companion's role lives in the stored forced role, which the combat AI reads before the `.tb` role order: gearup reads the
    // same stored code first, and only a single tank/healer/dps code (ChatHelper.h BOT_ROLE_*) is an order.
    CHECK(g::GearupRoleCode(2, 0, false) == 2);          // a hired healer priest
    CHECK(g::GearupRoleCode(0, 1, false) == 1);          // nothing stored: the `.tb` order
    CHECK(g::GearupRoleCode(1, 4, false) == 1);          // the stored role outranks the order
    CHECK(g::GearupRoleCode(3, 4, false) == 4);          // more than one bit is not a single role
    // A stored dps role does not outrank the bear kit (a level 10-19 feral hires with a dps role but has no Cat Form and is played as a
    // bear); the player's own `.tb role dps` order does.
    CHECK(g::OrderedRoleFor(g::GearupRoleCode(4, 0, true), true) == g::Role::Tank);
    CHECK(g::OrderedRoleFor(g::GearupRoleCode(4, 4, true), true) == g::Role::Dps);
    CHECK(g::OrderedRoleFor(g::GearupRoleCode(4, 0, false), false) == g::Role::Dps);
    CHECK(g::OrderedRoleFor(g::GearupRoleCode(1, 0, true), true) == g::Role::Tank);
    CHECK(g::OrderedRoleFor(g::GearupRoleCode(0, 0, true), true) == g::Role::Tank);
    CHECK(g::OrderedRoleFor(g::GearupRoleCode(2, 0, false), false) == g::Role::Healer);
    CHECK(g::ResolveRole(1, g::Role::None, g::OrderedRoleFor(0, false), Tabs(0, 0, 0)) == g::Role::Melee);   // unordered warrior, no talents
    CHECK(g::ResolveRole(1, g::Role::None, g::OrderedRoleFor(0, false), Tabs(31, 0, 0)) == g::Role::Melee);  // arms with a starter shield
    CHECK(g::ResolveRole(1, g::Role::None, g::OrderedRoleFor(1, false), Tabs(31, 0, 0)) == g::Role::Tank);   // ordered tank
    CHECK(g::ResolveRole(11, g::Role::None, g::OrderedRoleFor(0, true), Tabs(0, 31, 0)) == g::Role::Tank);   // the bear kit
    CHECK(g::ResolveRole(11, g::Role::None, g::OrderedRoleFor(0, false), Tabs(0, 31, 0)) == g::Role::Melee); // the cat

    CHECK(Resolve(5, "", Tabs(5, 30, 0)) == g::Role::Healer);     // holy priest
    CHECK(Resolve(5, "", Tabs(31, 0, 0)) == g::Role::Healer);     // discipline
    CHECK(Resolve(5, "", Tabs(0, 0, 31)) == g::Role::Caster);     // shadow
    CHECK(Resolve(5, "") == g::Role::Caster);                     // no talents: the class default
    CHECK(Resolve(2, "", Tabs(31, 0, 0)) == g::Role::Healer);
    CHECK(Resolve(2, "", Tabs(0, 31, 0)) == g::Role::Tank);
    CHECK(Resolve(2, "", Tabs(0, 0, 31)) == g::Role::Melee);
    CHECK(Resolve(1, "", Tabs(0, 0, 31)) == g::Role::Tank);       // protection warrior
    CHECK(Resolve(1, "", Tabs(31, 10, 0)) == g::Role::Melee);
    CHECK(Resolve(7, "", Tabs(0, 0, 31)) == g::Role::Healer);     // restoration shaman
    CHECK(Resolve(7, "", Tabs(31, 0, 0)) == g::Role::Caster);
    CHECK(Resolve(11, "", Tabs(0, 31, 0)) == g::Role::Melee);     // feral
    // A bear kit the combat factory plays as a tank (the caller passes forced=Tank for it) is geared as a tank, not as the feral tab's melee.
    CHECK(Resolve(11, "", Tabs(0, 31, 0), g::Role::Tank) == g::Role::Tank);
    CHECK(Resolve(11, "", Tabs(0, 0, 31)) == g::Role::Healer);
    CHECK(Resolve(3, "", Tabs(0, 31, 0)) == g::Role::Ranged);
    CHECK(Resolve(3, "") == g::Role::Ranged);
    CHECK(Resolve(4, "", Tabs(31, 0, 0)) == g::Role::Melee);
    // An ordered Protection spec on a paladin with Retribution points: the combat kit's tab (1) is what counts, so gearup gives the tank kit.
    CHECK(g::ResolveRole(2, g::Role::None, g::Role::None, 1) == g::Role::Tank);
    CHECK(g::ResolveRole(2, g::Role::Melee, g::Role::None, 1) == g::Role::Melee);   // an explicit word still wins
    // A tie goes to the lower tab; a bot with no talents is not read as a tank (a low-level shaman gets the melee default).
    CHECK(Resolve(2, "", Tabs(20, 20, 0)) == g::Role::Healer);
    CHECK(Resolve(7, "") == g::Role::Melee);
    CHECK(g::RoleForTab(7, Tabs(0, 0, 0)) == g::Role::None);
    CHECK(g::RoleForTab(7, -1) == g::Role::None);
    // The forced tank/healer role outranks the tree, and a named word outranks both.
    CHECK(Resolve(7, "", Tabs(0, 31, 0), g::Role::Tank) == g::Role::Tank);
    CHECK(Resolve(2, "", Tabs(0, 0, 31), g::Role::Healer) == g::Role::Healer);
    CHECK(Resolve(2, "melee", Tabs(31, 0, 0), g::Role::Healer) == g::Role::Melee);
    // A stored `.bot role dps` order reads like the word `dps`: a holy priest ordered to dps is geared as a caster, not a healer.
    CHECK(Resolve(5, "", Tabs(5, 30, 0), g::Role::Dps) == g::Role::Caster);
    CHECK(Resolve(2, "", Tabs(31, 0, 0), g::Role::Dps) == g::Role::Melee);
    CHECK(Resolve(3, "", Tabs(0, 31, 0), g::Role::Dps) == g::Role::Ranged);
    CHECK(Resolve(5, "heal", Tabs(0, 0, 31), g::Role::Dps) == g::Role::Healer);   // the word wins over the order
}

// B: a rogue's and a feral druid's melee kit is agility-first, a warrior's strength-first; a hunter wants agility, ranged attack power and
// a ranged weapon.
void TestAgilityAndRangedWeights()
{
    g::ItemFacts agilityHelm;
    agilityHelm.Add(g::StatAgility, 20);
    agilityHelm.Add(g::StatStamina, 10);
    g::ItemFacts strengthHelm;
    strengthHelm.Add(g::StatStrength, 20);
    strengthHelm.Add(g::StatStamina, 10);
    CHECK(g::ScoreItem(agilityHelm, g::Role::Melee, 4) > g::ScoreItem(strengthHelm, g::Role::Melee, 4));     // rogue
    CHECK(g::ScoreItem(agilityHelm, g::Role::Melee, 11) > g::ScoreItem(strengthHelm, g::Role::Melee, 11));   // feral druid
    CHECK(g::ScoreItem(strengthHelm, g::Role::Melee, 1) > g::ScoreItem(agilityHelm, g::Role::Melee, 1));     // warrior
    CHECK(g::ScoreItem(strengthHelm, g::Role::Melee, 2) > g::ScoreItem(agilityHelm, g::Role::Melee, 2));     // paladin
    CHECK(g::ScoreItem(agilityHelm, g::Role::Ranged, 3) > g::ScoreItem(strengthHelm, g::Role::Ranged, 3));   // hunter
    // A rogue's strength still counts, below agility.
    CHECK(g::ScoreItem(strengthHelm, g::Role::Melee, 4) > g::ScoreItem(g::ItemFacts{}, g::Role::Melee, 4));

    // Ranged attack power (stat 39) is the hunter's own stat.
    g::ItemFacts rap;
    rap.Add(g::StatRangedAttackPower, 30);
    g::ItemFacts intellect;
    intellect.Add(g::StatIntellect, 30);
    CHECK(g::ScoreItem(rap, g::Role::Ranged, 3) > g::ScoreItem(intellect, g::Role::Ranged, 3));
    CHECK(g::ScoreItem(rap, g::Role::Ranged, 3) > 0);

    // A bow beats a melee weapon of the same damage for a hunter; a melee class still takes the melee weapon.
    g::ItemFacts bow;
    bow.weaponDps = 30;
    bow.rangedWeapon = true;
    g::ItemFacts sword;
    sword.weaponDps = 30;
    CHECK(g::ScoreItem(bow, g::Role::Ranged, 3) > g::ScoreItem(sword, g::Role::Ranged, 3));
    CHECK(g::ScoreItem(sword, g::Role::Melee, 1) >= g::ScoreItem(bow, g::Role::Melee, 1));

    // Through the choice itself: the ranged slot takes the stronger bow, and the melee weapon's own score stays low for a hunter.
    g::ItemFacts weakGun;
    weakGun.weaponDps = 20;
    weakGun.rangedWeapon = true;
    std::vector<g::Candidate> pool = {
        Make(1701, g::kQualityRare, 50, 45, 15, kWeapon, 3, g::ScoreItem(weakGun, g::Role::Ranged, 3)),
        Make(1700, g::kQualityRare, 50, 45, 15, kWeapon, 2, g::ScoreItem(bow, g::Role::Ranged, 3)),
    };
    CHECK(g::ChooseBest(pool, Slot(3, g::Role::Ranged, 50, 17)) == 1700);
    CHECK(g::ScoreItem(sword, g::Role::Ranged, 3) < g::ScoreItem(weakGun, g::Role::Ranged, 3));
}

// C: Forever stores spell hit and crit as the generic ratings 31/32: a caster or healer prices them, in the real item rows.
void TestCasterHitAndCrit()
{
    // Brightspark Gloves (+1% spell crit stored as stat 32: 14 rating points at level 60) against same-level intellect-only gloves.
    g::ItemFacts brightspark;
    brightspark.Add(g::StatCrit, 14);
    g::ItemFacts intellectGloves;
    intellectGloves.Add(g::StatIntellect, 8);
    CHECK(g::ScoreItem(brightspark, g::Role::Caster, 8) > g::ScoreItem(intellectGloves, g::Role::Caster, 8));
    CHECK(g::ScoreItem(brightspark, g::Role::Caster, 8) > 0);
    // Scepter of Interminable Focus: spell hit and crit as 31 and 32.
    g::ItemFacts scepter;
    scepter.Add(g::StatHit, 14);
    scepter.Add(g::StatCrit, 14);
    CHECK(g::ScoreItem(scepter, g::Role::Caster, 9) > g::ScoreItem(brightspark, g::Role::Caster, 9));
    // A healer reads the crit as its spell crit; a hit rating means nothing to it.
    CHECK(g::ScoreItem(brightspark, g::Role::Healer, 5) > 0);
    CHECK(g::StatWeight(g::Role::Healer, g::StatHit) == 0);
    // The ids Forever never stores stay unpriced.
    CHECK(g::StatWeight(g::Role::Caster, 18) == 0);
    CHECK(g::StatWeight(g::Role::Caster, 21) == 0);
    CHECK(g::StatWeight(g::Role::Healer, 21) == 0);
}

// D: school spell damage (85-89), ranged attack power (39) and block value (48) count; a tank prefers stamina and defence and a shield.
void TestSchoolBlockAndTank()
{
    // A school counts only for a class that casts it: frost damage helps a mage, never a shadow priest.
    struct SchoolCase { uint8_t playerClass; uint8_t school; bool counts; };
    for (SchoolCase c : { SchoolCase{ 8, g::StatFrostDamage, true }, SchoolCase{ 8, g::StatFireDamage, true }, SchoolCase{ 8, g::StatArcaneDamage, true },
                          SchoolCase{ 8, g::StatShadowDamage, false }, SchoolCase{ 8, g::StatNatureDamage, false },
                          SchoolCase{ 9, g::StatShadowDamage, true }, SchoolCase{ 9, g::StatFireDamage, true }, SchoolCase{ 9, g::StatFrostDamage, false },
                          SchoolCase{ 5, g::StatShadowDamage, true }, SchoolCase{ 5, g::StatFrostDamage, false }, SchoolCase{ 5, g::StatFireDamage, false },
                          SchoolCase{ 7, g::StatNatureDamage, true }, SchoolCase{ 7, g::StatShadowDamage, false },
                          SchoolCase{ 11, g::StatArcaneDamage, true }, SchoolCase{ 11, g::StatFireDamage, false } })
    {
        g::ItemFacts item;
        item.Add(c.school, 20);
        CHECK((g::ScoreItem(item, g::Role::Caster, c.playerClass) > 0) == c.counts);
        CHECK(g::ScoreItem(item, g::Role::Melee, 1) == 0);
    }
    // By spec: a fire mage keeps general spell power over frost-only damage, a frost mage the other way, an unknown spec counts both.
    {
        g::ItemFacts frost;
        frost.Add(g::StatFrostDamage, 20);
        g::ItemFacts fire;
        fire.Add(g::StatFireDamage, 20);
        g::ItemFacts spellPower;
        spellPower.Add(g::StatSpellPower, 10);
        CHECK(g::ScoreItem(spellPower, g::Role::Caster, 8, 1) > g::ScoreItem(frost, g::Role::Caster, 8, 1));   // fire mage
        CHECK(g::ScoreItem(fire, g::Role::Caster, 8, 1) > g::ScoreItem(spellPower, g::Role::Caster, 8, 1));
        CHECK(g::ScoreItem(frost, g::Role::Caster, 8, 2) > g::ScoreItem(spellPower, g::Role::Caster, 8, 2));   // frost mage
        CHECK(g::ScoreItem(fire, g::Role::Caster, 8, 2) > 0 && g::ScoreItem(fire, g::Role::Caster, 8, 2) < g::ScoreItem(spellPower, g::Role::Caster, 8, 2));   // a fire mage's side school, half weight
        CHECK(g::ScoreItem(frost, g::Role::Caster, 8, 0) > 0 && g::ScoreItem(frost, g::Role::Caster, 8, 0) < g::ScoreItem(frost, g::Role::Caster, 8, 2));   // arcane: frostbolt is a side spell
        CHECK(g::ScoreItem(frost, g::Role::Caster, 8, -1) > 0 && g::ScoreItem(fire, g::Role::Caster, 8, -1) > 0);
        g::ItemFacts shadow;
        shadow.Add(g::StatShadowDamage, 20);
        for (int tab = 0; tab < 3; ++tab)   // every warlock tree casts shadow bolts and Immolate
            CHECK(g::ScoreItem(fire, g::Role::Caster, 9, tab) > 0 && g::ScoreItem(shadow, g::Role::Caster, 9, tab) > 0);
        g::ItemFacts frostOnly;
        frostOnly.Add(g::StatFrostDamage, 20);
        CHECK(g::ScoreItem(frostOnly, g::Role::Caster, 9, 0) == 0);
    }
    // Twenty frost damage is worth nothing to a shadow priest and so never beats twelve general spell power.
    {
        g::ItemFacts frost;
        frost.Add(g::StatFrostDamage, 20);
        g::ItemFacts spellPower;
        spellPower.Add(g::StatSpellPower, 12);
        CHECK(g::ScoreItem(spellPower, g::Role::Caster, 5) > g::ScoreItem(frost, g::Role::Caster, 5));
    }
    CHECK(g::StatWeight(g::Role::Tank, g::StatBlockValue) > 0);
    CHECK(g::StatWeight(g::Role::Ranged, g::StatRangedAttackPower) > 0);

    // A tank prefers stamina and defence to strength, and a shield (block value) to an intellect off hand.
    g::ItemFacts staminaDefence;
    staminaDefence.Add(g::StatStamina, 20);
    staminaDefence.Add(g::StatDefense, 6);
    g::ItemFacts strengthChest;
    strengthChest.Add(g::StatStrength, 26);
    CHECK(g::ScoreItem(staminaDefence, g::Role::Tank, 1) > g::ScoreItem(strengthChest, g::Role::Tank, 1));

    g::ItemFacts shield;
    shield.armour = 1800;
    shield.blockValue = 30;
    shield.Add(g::StatStamina, 8);
    g::ItemFacts frill;
    frill.Add(g::StatIntellect, 12);
    frill.Add(g::StatSpirit, 8);
    CHECK(g::ScoreItem(shield, g::Role::Tank, 1) > g::ScoreItem(frill, g::Role::Tank, 1));
    // The block value counts: of two shields with the same armour the higher block wins.
    g::ItemFacts softShield = shield;
    softShield.blockValue = 10;
    CHECK(g::ScoreItem(shield, g::Role::Tank, 1) > g::ScoreItem(softShield, g::Role::Tank, 1));
    std::vector<g::Candidate> pool = {
        Make(1800, g::kQualityRare, 50, 45, kInvShield, kArmor, kShield, g::ScoreItem(softShield, g::Role::Tank, 1)),
        Make(1801, g::kQualityRare, 50, 45, kInvShield, kArmor, kShield, g::ScoreItem(shield, g::Role::Tank, 1)),
        Make(1802, g::kQualityRare, 50, 45, kInvHoldable, kArmor, 0, g::ScoreItem(frill, g::Role::Tank, 1)),
    };
    CHECK(g::ChooseBest(pool, Slot(1, g::Role::Tank, 50, kOffhand)) == 1801);
}

// 6: a hunter wears mail from level 40 (the policy allows leather too); a leather piece with strength and agility used to outscore the
// mail. The preferred armour type orders candidates of one quality, and it is not a stat: weak mail never displaces strong worn leather.
void TestHunterWearsMail()
{
    g::ItemFacts leather;
    leather.Add(g::StatAgility, 20);
    leather.Add(g::StatStrength, 12);
    g::ItemFacts mail;   // 152 against the leather's 160: inside the five percent band
    mail.Add(g::StatAgility, 19);
    g::ItemFacts muchWorseMail;   // 144: ten percent below
    muchWorseMail.Add(g::StatAgility, 18);
    g::ItemFacts weakMail;
    weakMail.Add(g::StatStamina, 5);
    g::ItemFacts strongLeather;
    strongLeather.Add(g::StatAgility, 30);

    auto candidate = [](uint32_t id, uint8_t subClass, g::ItemFacts const& facts, uint32_t level) {
        g::Candidate c = Make(id, g::kQualityRare, 40, 30, kChest, kArmor, subClass, g::ScoreItem(facts, g::Role::Ranged, 3));
        c.armourRank = g::ArmourRank(kArmor, subClass, 3, level);
        return c;
    };
    // Mail first at level 40 and up, whatever the leather's stat line; at 39 mail is not preferred (the hunter wears leather then).
    {
        std::vector<g::Candidate> pool = { candidate(1900, kLeather, leather, 50), candidate(1901, kMail, mail, 50) };
        CHECK(pool[0].score > pool[1].score);   // the leather's stat line is the stronger one
        CHECK(g::ChooseBest(pool, Slot(3, g::Role::Ranged, 50, 4)) == 1901);
        g::OrderCandidates(pool);
        CHECK(pool[0].itemId == 1901 && pool[1].itemId == 1900);
    }
    // Mail is a tie-break inside the band only: mail ten percent weaker never goes before the leather (empty slot), and the next run
    // keeps what it chose (no flip back).
    {
        std::vector<g::Candidate> pool = { candidate(1900, kLeather, leather, 50), candidate(1903, kMail, muchWorseMail, 50) };
        CHECK(g::ChooseBest(pool, Slot(3, g::Role::Ranged, 50, 4)) == 1900);
        g::Candidate const wornLeather = pool[0];
        CHECK(!g::Replaces(pool[1], wornLeather));
        // Inside the band: the mail replaces the worn leather, and the leather does not replace the worn mail back.
        g::Candidate const inBand = candidate(1901, kMail, mail, 50);
        CHECK(g::Replaces(inBand, wornLeather));
        CHECK(!g::Replaces(wornLeather, inBand));
        CHECK(g::ChooseBest(std::vector<g::Candidate>{ wornLeather }, Slot(3, g::Role::Ranged, 50, 4), &inBand) == 0);
        // A much better piece still replaces worn mail, whatever its armour type.
        g::ItemFacts stronger;
        stronger.Add(g::StatAgility, 30);
        CHECK(g::Replaces(candidate(1904, kLeather, stronger, 50), inBand));
    }
    // The order is a strict weak order for the sort: a promoted mail piece sits ahead of the rest, which keep the score order.
    {
        std::vector<g::Candidate> pool = { candidate(1905, kLeather, leather, 50), candidate(1906, kLeather, mail, 50),
                                           candidate(1907, kMail, mail, 50), candidate(1908, kMail, muchWorseMail, 50) };
        g::OrderCandidates(pool);
        CHECK(pool[0].itemId == 1907 && pool[1].itemId == 1905 && pool[2].itemId == 1906 && pool[3].itemId == 1908);
    }
    {
        std::vector<g::Candidate> pool = { candidate(1900, kLeather, leather, 39), candidate(1901, kMail, mail, 39) };
        CHECK(g::ChooseBest(pool, Slot(3, g::Role::Ranged, 39, 4)) == 1900);
    }
    // A slot that only has leather still gets leather.
    {
        std::vector<g::Candidate> pool = { candidate(1900, kLeather, leather, 50) };
        CHECK(g::ChooseBest(pool, Slot(3, g::Role::Ranged, 50, 4)) == 1900);
    }
    // Weak mail does not displace better worn leather (the armour type is no stat), but mail with the same stats does take its place.
    {
        g::Candidate const worn = candidate(1910, kLeather, strongLeather, 50);
        std::vector<g::Candidate> pool = { candidate(1911, kMail, weakMail, 50) };
        CHECK(g::ChooseBest(pool, Slot(3, g::Role::Ranged, 50, 4), &worn) == 0);
        g::ItemFacts sameStats = strongLeather;
        std::vector<g::Candidate> same = { candidate(1912, kMail, sameStats, 50) };
        CHECK(g::ChooseBest(same, Slot(3, g::Role::Ranged, 50, 4), &worn) == 1912);
    }
    CHECK(g::ArmourRank(kArmor, kMail, 4, 50) == 0);   // a rogue has no heavier type to prefer
    CHECK(g::ArmourRank(kArmor, kMail, 3, 40) == 1);
    CHECK(g::ArmourRank(kArmor, kMail, 3, 39) == 0);
    CHECK(g::ArmourRank(kArmor, kLeather, 3, 50) == 0);
    CHECK(g::ArmourRank(kWeapon, kMail, 3, 50) == 0);
}
} // namespace

int main()
{
    TestRoleWeights();
    TestQualityAndDeterminism();
    TestWeaponChoice();
    TestRogueDaggerSpecs();
    TestOffhandRoom();
    TestSlotReservation();
    TestPairedSlots();
    TestImplicitCasterPower();
    TestImprovementBeforeQuality();
    TestTwoHandBeatsPair();
    TestReplacementRule();
    TestReplaceNeverGrantsPastTheWornPiece();
    TestProficiency();
    TestArmorFallback();
    TestLevelCap();
    TestWords();
    TestReplacedPieceDestroy();
    TestRoleWordsPerClass();
    TestRoleFromTalents();
    TestAgilityAndRangedWeights();
    TestCasterHitAndCrit();
    TestSchoolBlockAndTank();
    TestHunterWearsMail();

    if (g_fail)
    {
        std::printf("test_gearup_pure: %d checks, %d failed\n", g_checks, g_fail);
        return 1;
    }
    std::printf("test_gearup_pure: %d checks passed\n", g_checks);
    return 0;
}
