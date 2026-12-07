// Compiled behavioral check of forever/src/host/TbHostBank.cpp against forever/tools/bank_fakes.
//
// It drives the real host word through the fake core, and its first case reproduces the live run that reported the word
// blocked: the bot stood on Stormwind's `Aldwin Laughlin <Guild Master>` (npcflag 0xC0001, no BANKER bit), 47 yd from
// the nearest bank teller, and the word answered `no banker nearby`. The check pins that answer with the distance, and
// the next cases prove list/deposit/withdraw when the bot really is beside a banker.
#include "CellImpl.h"
#include "Creature.h"
#include "GameObject.h"
#include "GridNotifiers.h"
#include "Item.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "TbBotMgr.h"
#include "host/TbBankPure.h"
#include "host/TbHostBank.h"
#include "host/TbHostGuild.h"
#include "host/TbHostGuildOrders.h"
#include "host/TbHostTown.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "runtime/PlayerbotAIStorage.h"

#include <cstdio>
#include <list>
#include <memory>
#include <string>
#include <vector>

namespace
{
namespace go = tbhost::guild_orders;

int g_checks = 0;
int g_fail = 0;

#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_LINE(got, want) do { ++g_checks; if ((got) != (want)) { ++g_fail; \
    std::printf("FAIL %s:%d: got <%s> want <%s>\n", __FILE__, __LINE__, (got).c_str(), std::string(want).c_str()); } } while (0)

ObjectGuid NextGuid()
{
    static uint32_t next = 0x1000;
    return ObjectGuid(++next);
}

struct World
{
    std::vector<GameObject*> vaults;
    go::GuildBankVisit visit;
    int visitCalls = 0;
};

World g_world;
ObjectMgr g_objectMgr;
Player g_bot;
Player g_owner;
Player g_stranger;
PlayerbotAI g_ai;

std::vector<std::unique_ptr<Creature>> g_creatureStore;
std::vector<std::unique_ptr<GameObject>> g_goStore;
std::vector<std::unique_ptr<Item>> g_itemStore;

ItemTemplate* AddTemplate(uint32_t entry, char const* name)
{
    ItemTemplate& tpl = g_objectMgr.items[entry];
    tpl.id = entry;
    tpl.name = name;
    return &tpl;
}

Item* MakeItem(uint32_t entry, uint32_t count)
{
    g_itemStore.emplace_back(new Item());
    Item* item = g_itemStore.back().get();
    item->entry = entry;
    item->count = count;
    item->tpl = g_objectMgr.GetItemTemplate(entry);
    return item;
}

// A carried item at INVENTORY_SLOT_BAG_0 `slot`, with the bag/slot the core reads back on RemoveItem.
Item* PutInBackpack(uint32_t entry, uint32_t count, uint8_t slot)
{
    Item* item = MakeItem(entry, count);
    item->bagSlot = INVENTORY_SLOT_BAG_0;
    item->slot = slot;
    g_bot.backpack[slot] = item;
    return item;
}

Creature* AddCreature(char const* name, uint32_t npcFlags, float x, float y, float z)
{
    g_creatureStore.emplace_back(new Creature());
    Creature* creature = g_creatureStore.back().get();
    creature->guid = NextGuid();
    creature->name = name;
    creature->npcFlags = npcFlags;
    creature->posX = x;
    creature->posY = y;
    creature->posZ = z;
    BankTestCreatures().push_back(creature);
    return creature;
}

GameObject* AddVault(float x, float y, float z)
{
    g_goStore.emplace_back(new GameObject());
    GameObject* vault = g_goStore.back().get();
    vault->guid = NextGuid();
    vault->posX = x;
    vault->posY = y;
    vault->posZ = z;
    g_world.vaults.push_back(vault);
    return vault;
}

// The engine's InventoryParseItems for this test: a bare entry id, checked in the bags or in every bank tab.
std::list<Item*> ParseByEntry(std::string const& query, IterateItemsMask mask)
{
    std::list<Item*> found;
    if (query.empty())
        return found;
    uint32_t entry = 0;
    std::size_t used = 0;
    try
    {
        entry = uint32_t(std::stoul(query, &used));
    }
    catch (...)
    {
        return found;
    }
    if (!entry || used != query.size())
        return found;

    if (mask == IterateItemsMask::ITERATE_ITEMS_IN_BAGS)
    {
        for (auto const& [slot, item] : g_bot.backpack)
            if (item && item->GetEntry() == entry)
                found.push_back(item);
    }
    else if (mask == IterateItemsMask::ITERATE_ITEMS_IN_BANK)
    {
        for (Bag& tab : g_bot.bankTabs)
            for (Item* item : tab.contents)
                if (item && item->GetEntry() == entry)
                    found.push_back(item);
    }
    return found;
}

struct Answer
{
    bool claimed = false;
    std::vector<std::string> lines;

    std::string Joined() const
    {
        std::string out;
        for (std::string const& line : lines)
            out += (out.empty() ? "" : " | ") + line;
        return out;
    }
};

Answer Ask(Player& sender, std::string const& text, bool party = false)
{
    sender.whispers.clear();
    Answer answer;
    answer.claimed = tbhost::bank::HandleChat(&g_bot, &sender, party, text);
    answer.lines = sender.whispers;
    return answer;
}

void Reset()
{
    g_creatureStore.clear();
    g_goStore.clear();
    g_itemStore.clear();
    BankTestCreatures().clear();
    g_world = World{};
    g_objectMgr.items.clear();
    sObjectMgr = &g_objectMgr;

    g_bot = Player();
    g_owner = Player();
    g_stranger = Player();
    g_ai = PlayerbotAI();

    sPlayerbotAIConfig.sightDistance = 60.0f;
    sPlayerbotAIConfig.commandSeparator.clear();

    g_owner.guid = NextGuid();
    g_owner.name = "Liveba";
    g_stranger.guid = NextGuid();
    g_stranger.name = "Moreliana";
    g_bot.guid = NextGuid();
    g_bot.name = "Wink";
    g_bot.bankTabCount = 1;
    for (Bag& tab : g_bot.bankTabs)
        tab.contents.assign(36, nullptr);

    TortoiseBots::BotMgr::Instance().ClearBots();
    TortoiseBots::BotMgr::Instance().MarkBot(g_bot.GetGUID());
    g_ai.owner = &g_owner;
    g_ai.parseItems = ParseByEntry;
    g_bot.ai = &g_ai;

    AddTemplate(2589, "Linen Cloth");
    AddTemplate(2592, "Wool Cloth");
}

// The live staging: Stormwind, bot on the guild master's spawn point, the three bank tellers where the world data puts
// them (-8931.23/605.80, -8935.27/613.14, -8939.28/620.54 at z 99.6), so 47 / 50 / 55 yd away.
void StageLiveStormwind()
{
    g_bot.posX = -8885.25f;
    g_bot.posY = 614.395f;
    g_bot.posZ = 95.2576f;
    AddCreature("Aldwin Laughlin", 0x000C0001u, -8885.25f, 614.395f, 95.2576f);
    AddCreature("Olivia Burnside", UNIT_NPC_FLAG_BANKER | 0x1u, -8931.23f, 605.801f, 99.606f);
    AddCreature("Newton Burnside", UNIT_NPC_FLAG_BANKER | 0x1u, -8935.27f, 613.135f, 99.606f);
    AddCreature("John Burnside", UNIT_NPC_FLAG_BANKER | 0x1u, -8939.28f, 620.538f, 99.606f);
}

void StageBesideNewtonBurnside()
{
    StageLiveStormwind();
    g_bot.posX = -8935.27f;
    g_bot.posY = 613.135f;
    g_bot.posZ = 99.606f;
}

void TestLiveRunRefusal()
{
    Reset();
    StageLiveStormwind();

    Answer answer = Ask(g_owner, "bank");
    CHECK(answer.claimed);
    CHECK_LINE(answer.Joined(), "no banker nearby (nearest 47 yd away)");

    // The same line from the addon's party form names the bot.
    Reset();
    StageLiveStormwind();
    Answer party = Ask(g_owner, "Wink bank", true);
    CHECK(party.claimed);
    CHECK_LINE(party.Joined(), "no banker nearby (nearest 47 yd away)");
}

void TestNoBankerInSight()
{
    Reset();
    g_bot.posX = 0.0f;
    g_bot.posY = 0.0f;
    g_bot.posZ = 0.0f;
    AddCreature("Aldwin Laughlin", 0x000C0001u, 0.0f, 1.0f, 0.0f);

    Answer answer = Ask(g_owner, "bank");
    CHECK(answer.claimed);
    CHECK_LINE(answer.Joined(), "no banker nearby");
}

void TestListDepositWithdraw()
{
    Reset();
    StageBesideNewtonBurnside();

    g_bot.bankTabs[0].contents[0] = MakeItem(2589, 5);

    Answer list = Ask(g_owner, "bank");
    CHECK(list.claimed);
    CHECK_LINE(list.Joined(), "=== Bank === | [Linen Cloth]x5");

    Item* wool = PutInBackpack(2592, 3, 35);
    Answer deposit = Ask(g_owner, "bank 2592");
    CHECK(deposit.claimed);
    CHECK_LINE(deposit.Joined(), "put [Wool Cloth]x3 to bank");
    CHECK(g_bot.backpack.find(35) == g_bot.backpack.end());
    CHECK(g_bot.bankTabs[0].contents[1] == wool);
    CHECK(wool->GetBagSlot() == BANK_SLOT_BAG_START);

    Answer after = Ask(g_owner, "bank");
    CHECK_LINE(after.Joined(), "=== Bank === | [Linen Cloth]x5 | [Wool Cloth]x3");

    Answer withdraw = Ask(g_owner, "bank -2592");
    CHECK(withdraw.claimed);
    CHECK_LINE(withdraw.Joined(), "got [Wool Cloth]x3 from bank");
    CHECK(g_bot.bankTabs[0].contents[1] == nullptr);
    CHECK(g_bot.backpack[35] == wool);
    CHECK(wool->GetBagSlot() == INVENTORY_SLOT_BAG_0);
}

void TestFreeFirstTabAtBanker()
{
    Reset();
    StageBesideNewtonBurnside();

    // Live bug: the core starts a character without character tab 0, so the personal words answered `bank: no room`.
    g_bot.bankTabCount = 0;

    Answer list = Ask(g_owner, "bank");
    CHECK(list.claimed);
    CHECK_LINE(list.Joined(), "=== Bank ===");
    CHECK(g_bot.freeBankTabGrants == 1);
    CHECK(g_bot.bankTabCount == 1);

    Item* wool = PutInBackpack(2592, 3, 35);
    Answer deposit = Ask(g_owner, "bank 2592");
    CHECK_LINE(deposit.Joined(), "put [Wool Cloth]x3 to bank");
    CHECK(g_bot.bankTabs[0].contents[0] == wool);
    CHECK(g_bot.freeBankTabGrants == 1);   // the free tab is bought once, never again

    // Away from the banker nothing is bought.
    Reset();
    StageLiveStormwind();
    g_bot.bankTabCount = 0;
    CHECK_LINE(Ask(g_owner, "bank").Joined(), "no banker nearby (nearest 47 yd away)");
    CHECK(g_bot.freeBankTabGrants == 0);
}

void TestUnknownItemAndFullBank()
{
    Reset();
    StageBesideNewtonBurnside();

    CHECK_LINE(Ask(g_owner, "bank 999").Joined(), "bank: no '999' in my bags");
    CHECK_LINE(Ask(g_owner, "bank -999").Joined(), "bank: no '999' in my bank");

    for (uint32_t index = 0; index < g_bot.bankTabs[0].contents.size(); ++index)
        g_bot.bankTabs[0].contents[index] = MakeItem(2589, 1);
    PutInBackpack(2592, 1, 35);
    CHECK_LINE(Ask(g_owner, "bank 2592").Joined(), "bank: no room");
}

void TestOwnerTierAndClaimBoundary()
{
    Reset();
    StageBesideNewtonBurnside();

    Answer stranger = Ask(g_stranger, "bank");
    CHECK(!stranger.claimed);
    CHECK(stranger.lines.empty());

    Answer other = Ask(g_owner, "banky");
    CHECK(!other.claimed);

    sPlayerbotAIConfig.commandSeparator = "|";
    Answer chained = Ask(g_owner, "bank | follow");
    CHECK(!chained.claimed);
    sPlayerbotAIConfig.commandSeparator.clear();

    // A bot's own whisper is not claimed either; the engine's own words stay with the engine.
    TortoiseBots::BotMgr::Instance().MarkBot(g_owner.GetGUID());
    CHECK(!Ask(g_owner, "bank").claimed);
}

void TestGuildWord()
{
    Reset();
    g_world.visit.reason = "no-guild";
    CHECK_LINE(Ask(g_owner, "gbank").Joined(), "no guild");
    CHECK(g_world.visitCalls == 1);
    CHECK_LINE(Ask(g_owner, "gb").Joined(), "no guild");
    CHECK(g_world.visitCalls == 2);

    Reset();
    g_world.visit.reason = "no-banker";
    AddVault(10.0f, 0.0f, 0.0f);
    CHECK_LINE(Ask(g_owner, "gbank").Joined(), "no banker nearby (nearest 10 yd away)");

    Reset();
    g_world.visit.reason = "no-banker";
    CHECK_LINE(Ask(g_owner, "gbank").Joined(), "no banker nearby");

    Reset();
    g_world.visit.reason = "no-work";
    CHECK_LINE(Ask(g_owner, "gbank").Joined(), "no pending bank work");

    Reset();
    g_world.visit.refunded = true;
    g_world.visit.refundCopper = 1234;
    CHECK_LINE(Ask(g_owner, "gbank").Joined(), "guild bank: refunded 1234 copper");

    Reset();
    g_world.visit.delivered = true;
    g_world.visit.itemId = 2589;
    g_world.visit.deliveredCount = 5;
    CHECK_LINE(Ask(g_owner, "gbank").Joined(), "guild bank: delivered [Linen Cloth]x5");

    // The host must not answer a guild line from someone who is not the bot's owner or a GM.
    Reset();
    g_world.visit.delivered = true;
    g_world.visit.itemId = 2589;
    g_world.visit.deliveredCount = 5;
    CHECK(!Ask(g_stranger, "gbank").claimed);
    CHECK(g_world.visitCalls == 0);
}

} // namespace

namespace tbhost
{
namespace town
{

// The core's Player::GetNPCIfCanInteractWith, narrowed to the distance rule the bank gate relies on: alive, the asked
// flag, the same phase, not hostile, and within the creature's combat reach + 4 yd.
Creature* NpcIfCanInteract(Player* bot, ObjectGuid const& guid, uint32_t npcFlags)
{
    if (!bot || !bot->IsInWorld())
        return nullptr;
    for (Creature* creature : BankTestCreatures())
        if (creature->GetGUID() == guid)
        {
            if (!creature->IsAlive() || !creature->HasNpcFlag(npcFlags))
                return nullptr;
            if (!creature->InSamePhase(bot) || bot->IsHostileTo(creature))
                return nullptr;
            return bot->IsWithinDist(creature, creature->combatReach + 4.0f, true) ? creature : nullptr;
        }
    return nullptr;
}

} // namespace town

namespace guild
{

GameObject* FindGuildBanker(Player* bot, float maxDistYd)
{
    if (!bot)
        return nullptr;
    GameObject* best = nullptr;
    float bestDist = maxDistYd + 1.0f;
    for (GameObject* vault : g_world.vaults)
    {
        if (!vault->isSpawned() || vault->GetGoType() != GAMEOBJECT_TYPE_GUILD_BANK)
            continue;
        float const distance = bot->GetDistance(vault);
        if (distance <= maxDistYd && distance < bestDist)
        {
            bestDist = distance;
            best = vault;
        }
    }
    return best;
}

} // namespace guild
} // namespace tbhost

namespace tbhost
{
namespace guild_orders
{

GuildBankVisit RunGuildBankVisit(Player*)
{
    ++g_world.visitCalls;
    return g_world.visit;
}

// No order runs in this fake world: nothing is held back from the bank.
bool IsItemReservedForOrder(Player const*, uint32_t)
{
    return false;
}

} // namespace guild_orders
} // namespace tbhost

int main()
{
    TestLiveRunRefusal();
    TestNoBankerInSight();
    TestListDepositWithdraw();
    TestFreeFirstTabAtBanker();
    TestUnknownItemAndFullBank();
    TestOwnerTierAndClaimBoundary();
    TestGuildWord();

    if (g_fail)
    {
        std::printf("%d/%d bank host checks failed\n", g_fail, g_checks);
        return 1;
    }
    std::printf("all %d bank host checks passed\n", g_checks);
    return 0;
}
