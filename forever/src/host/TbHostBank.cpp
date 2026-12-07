// Issue #617: `bank` and `gbank` / `gb` (see host/TbBankPure.h for the grammar and the gate). The personal word lists the
// bank, deposits named bag items and withdraws named bank items through the core's own bag and bank calls. The guild word
// runs the order's pending bank work through the host's guild-bank seam: held guild gold is repaid, a planned guild-gold
// withdrawal finishes, and the carried order items are deposited (or mailed when every open tab refuses). Neither word
// walks the bot: a banker must already be in reach, so a far bot answers `no banker nearby` and stays put.
//
// The claim runs on the world thread from chatin::Resolve before the inbox push (and from `.tb hear`), so an answered
// line never reaches the engine. A line this file leaves alone (another word, a sender who is neither owner nor GM, a bot
// without an engine brain) is unchanged for the engine, which answers its own tier refusal.
#include "host/TbCoreGlue.h"
#include "host/TbHostBank.h"

#include "host/TbBankPure.h"
#include "host/TbHostGuild.h"
#include "host/TbHostGuildOrders.h"
#include "host/TbHostTown.h"

#include <cmath>
#include <cstdint>
#include <list>
#include <map>
#include <string>
#include <vector>

#include "CellImpl.h"
#include "Creature.h"
#include "GameObject.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "SharedDefines.h"
#include "World.h"

#include "TbBotMgr.h"
#include "runtime/PlayerbotAIStorage.h"
#include "playerbot/WorldPosition.h"
#include "playerbot/ChatHelper.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"

namespace tbhost
{
namespace bank
{
namespace
{
namespace bc = TortoiseBots::bankcmd;

void Tell(Player* bot, Player* to, std::string const& text)
{
    if (bot && to)
        bot->Whisper(text, LANG_UNIVERSAL, to);
}

// A banker the word may use: alive, in the bot's phase, not hostile, and close enough that the core's own interaction
// check accepts it. The scan covers the engine's NPC sight range (TB's `nearest npcs no los`), so a refusal can name how
// far the nearest banker was instead of only that there is none.
struct BankerLookup
{
    Creature* usable = nullptr;   // inside interaction reach: the word may act
    Creature* nearest = nullptr;  // any bank NPC in sight: the refusal's distance
};

float BankerScanYd()
{
    return sPlayerbotAIConfig.sightDistance > 0.0f ? sPlayerbotAIConfig.sightDistance : 30.0f;
}

BankerLookup FindBanker(Player* bot)
{
    BankerLookup out;
    if (!bot || !bot->IsInWorld() || !bot->FindMap())
        return out;

    float const range = BankerScanYd();
    std::list<Creature*> creatures;
    Trinity::AnyUnitInObjectRangeCheck check(bot, range);
    Trinity::CreatureListSearcher<Trinity::AnyUnitInObjectRangeCheck> searcher(bot, creatures, check);
    Cell::VisitGridObjects(bot, searcher, range);

    float nearestDist = range + 1.0f;
    float usableDist = range + 1.0f;
    for (Creature* creature : creatures)
    {
        if (!creature || !creature->IsAlive() || !creature->HasNpcFlag(UNIT_NPC_FLAG_BANKER))
            continue;
        if (!creature->InSamePhase(bot) || bot->IsHostileTo(creature))
            continue;
        float const distance = bot->GetDistance(creature);
        if (distance > range)
            continue;
        if (!out.nearest || distance < nearestDist)
        {
            nearestDist = distance;
            out.nearest = creature;
        }
        if (distance < usableDist &&
            tbhost::town::NpcIfCanInteract(bot, creature->GetGUID(), UNIT_NPC_FLAG_BANKER))
        {
            usableDist = distance;
            out.usable = creature;
        }
    }
    return out;
}

long DistanceYd(Player* bot, Creature* creature)
{
    return (bot && creature) ? long(std::lround(bot->GetDistance(creature))) : -1;
}

std::string ItemLink(uint32_t entry, uint32_t count)
{
    if (ItemTemplate const* tpl = sObjectMgr->GetItemTemplate(entry))
        return ai::ChatHelper::formatItem(tpl, int(count), 0);
    return std::to_string(entry) + "x" + std::to_string(count);
}

void ListBank(Player* bot, Player* sender)
{
    Tell(bot, sender, "=== Bank ===");
    std::map<uint32_t, uint32_t> counts;
    for (uint8_t slot = uint8_t(BANK_SLOT_BAG_START); slot < uint8_t(BANK_SLOT_BAG_END); ++slot)
    {
        Bag* bag = bot->GetBagByPos(slot);
        if (!bag)
            continue;
        for (uint32_t index = 0; index < bag->GetBagSize(); ++index)
        {
            Item* item = bag->GetItemByPos(index);
            if (item)
                counts[item->GetEntry()] += item->GetCount();
        }
    }
    // One item link per line, the shape the manager's bank panel parses.
    for (auto const& [entry, count] : counts)
        Tell(bot, sender, ItemLink(entry, count));
}

void DepositItems(Player* bot, Player* sender, PlayerbotAI* ai, std::string const& query)
{
    std::list<Item*> found = ai->InventoryParseItems(query, IterateItemsMask::ITERATE_ITEMS_IN_BAGS);
    if (found.empty())
    {
        Tell(bot, sender, "bank: no '" + query + "' in my bags");
        return;
    }

    std::map<uint32_t, uint32_t> banked;
    bool refused = false;
    bool reserved = false;
    for (Item* item : found)
    {
        if (!item || !item->IsInWorld())
            continue;
        // Stock an open guild order needs is kept in the bags, not banked.
        if (tbhost::guild_orders::IsItemReservedForOrder(bot, item->GetEntry()))
        {
            reserved = true;
            continue;
        }
        ItemPosCountVec dest;
        if (bot->CanBankItem(NULL_BAG, NULL_SLOT, dest, item, false) != EQUIP_ERR_OK)
        {
            refused = true;
            continue;
        }
        uint32_t const entry = item->GetEntry();
        uint32_t const count = item->GetCount();
        bot->RemoveItem(item->GetBagSlot(), item->GetSlot(), true);
        bot->ItemRemovedQuestCheck(entry, count);
        bot->BankItem(dest, item, true);
        banked[entry] += count;
    }

    if (banked.empty())
    {
        if (reserved)
            Tell(bot, sender, "bank: kept the guild order items in my bags");
        else
            Tell(bot, sender, refused ? "bank: no room" : "bank: nothing to bank");
        return;
    }
    if (reserved)
        Tell(bot, sender, "bank: kept the guild order items in my bags");
    for (auto const& [entry, count] : banked)
        Tell(bot, sender, "put " + ItemLink(entry, count) + " to bank");
}

void WithdrawItems(Player* bot, Player* sender, PlayerbotAI* ai, std::string const& query)
{
    std::list<Item*> found = ai->InventoryParseItems(query, IterateItemsMask::ITERATE_ITEMS_IN_BANK);
    if (found.empty())
    {
        Tell(bot, sender, "bank: no '" + query + "' in my bank");
        return;
    }

    std::map<uint32_t, uint32_t> got;
    bool bagsFull = false;
    for (Item* item : found)
    {
        if (!item || !item->IsInWorld())
            continue;
        ItemPosCountVec dest;
        if (bot->CanStoreItem(NULL_BAG, NULL_SLOT, dest, item, false) != EQUIP_ERR_OK)
        {
            bagsFull = true;
            continue;
        }
        uint32_t const entry = item->GetEntry();
        uint32_t const count = item->GetCount();
        bot->RemoveItem(item->GetBagSlot(), item->GetSlot(), true);
        if (!bot->StoreItem(dest, item, true))
            continue;
        bot->ItemAddedQuestCheck(entry, count);
        got[entry] += count;
    }

    if (got.empty())
    {
        Tell(bot, sender, bagsFull ? "bank: bags full" : "bank: nothing to withdraw");
        return;
    }
    for (auto const& [entry, count] : got)
        Tell(bot, sender, "got " + ItemLink(entry, count) + " from bank");
}

bool HandlePersonal(Player* bot, Player* sender, bc::Word const& word)
{
    BankerLookup const banker = FindBanker(bot);
    bc::Gate const gate = bc::JudgeGate(bc::Word::Kind::Personal, true, false, banker.usable != nullptr, true);
    if (gate != bc::Gate::Ok)
    {
        if (gate == bc::Gate::NoBanker)
            Tell(bot, sender, bc::NoBankerWord(DistanceYd(bot, banker.nearest)));
        else
            Tell(bot, sender, bc::GateWord(gate));
        return true;
    }

    if (!EnsureCharacterBankTab(bot, banker.usable))
    {
        Tell(bot, sender, "bank: no tab");
        return true;
    }

    if (word.action == bc::Word::Action::List)
    {
        ListBank(bot, sender);
        return true;
    }

    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai)
    {
        Tell(bot, sender, "bank: no engine");
        return true;
    }
    if (word.action == bc::Word::Action::Deposit)
        DepositItems(bot, sender, ai, word.query);
    else
        WithdrawItems(bot, sender, ai, word.query);
    return true;
}

bool HandleGuild(Player* bot, Player* sender)
{
    guild_orders::GuildBankVisit const visit = guild_orders::RunGuildBankVisit(bot);
    if (visit.reason == "no-guild")
    {
        Tell(bot, sender, bc::GateWord(bc::Gate::NoGuild));
        return true;
    }
    if (visit.reason == "no-banker")
    {
        GameObject* vault = tbhost::guild::FindGuildBanker(bot, BankerScanYd());
        Tell(bot, sender, bc::NoBankerWord(vault && bot ? long(std::lround(bot->GetDistance(vault))) : -1));
        return true;
    }

    auto refusal = [](std::string const& reason) -> std::string
    {
        if (reason == "bags-full")
            return "bags full";
        if (reason == "no-work" || reason == "no-items" || reason == "mailed" || reason.empty())
            return "";
        return "bank denied";
    };

    if (!visit.AnyWork())
    {
        std::string const word = refusal(visit.reason);
        if (word == "bank denied")
            Tell(bot, sender, "guild bank denied");
        else if (word == "bags full")
            Tell(bot, sender, "bank: bags full");
        else
            Tell(bot, sender, bc::GateWord(bc::Gate::NoWork));
        return true;
    }

    std::vector<std::string> parts;
    if (visit.refunded)
        parts.push_back("refunded " + std::to_string(visit.refundCopper) + " copper");
    if (visit.withdrewGuildGold)
        parts.push_back("withdrew " + std::to_string(visit.withdrawnCopper) + " copper");
    if (visit.delivered)
        parts.push_back(std::string(visit.mailed ? "bank denied, mailed " : "delivered ") +
            ItemLink(visit.itemId, visit.deliveredCount));
    std::string const refusalWord = refusal(visit.reason);
    if (!refusalWord.empty())
        parts.push_back(refusalWord);

    std::string line = "guild bank: ";
    for (std::size_t i = 0; i < parts.size(); ++i)
        line += (i == 0 ? "" : "; ") + parts[i];
    Tell(bot, sender, line);
    return true;
}

} // namespace

bool EnsureCharacterBankTab(Player* bot, Creature* banker)
{
    if (!bot)
        return false;
    if (bot->GetCharacterBankTabCount() > 0)
        return true;
    if (!banker || !tbhost::town::NpcIfCanInteract(bot, banker->GetGUID(), UNIT_NPC_FLAG_BANKER))
        return false;
    bot->GrantClassicFreeBankTab();
    return bot->GetCharacterBankTabCount() > 0;
}

bool HandleChat(Player* bot, Player* sender, bool party, std::string const& text)
{
    if (!bot || !sender || bot == sender)
        return false;
    if (TortoiseBots::BotMgr::Instance().IsBot(sender->GetGUID()))
        return false;
    // The bank word is the whole line: a chained line stays the engine's, so its other commands still run.
    if (!sPlayerbotAIConfig.commandSeparator.empty() &&
        text.find(sPlayerbotAIConfig.commandSeparator) != std::string::npos)
        return false;

    bc::Word const word = bc::Parse(text, party, bot->GetName());
    if (word.kind == bc::Word::Kind::None)
        return false;

    // The tier this word already has (PlayerbotAI.cpp AuthTierForCommand: Owner or GM). A sender the engine would refuse
    // is left to the engine, so a stranger still gets no reply and a group member gets the engine's one refusal line.
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai || !ai->IsBotOwnerOrGm(*sender))
        return false;

    if (word.kind == bc::Word::Kind::Guild)
        return HandleGuild(bot, sender);
    return HandlePersonal(bot, sender, word);
}
}
}
