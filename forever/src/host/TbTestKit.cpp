// Slice 3, host package H3: the test kit (spec decision D4): `.tb learn`, `.tb equip`, `.tb itemscan`. Core APIs only (no engine header); the commands
// refuse in a build without the engine, like every slice command. No id is written in this module: the driver passes spell and item ids from the
// data collaborator's lists (forever/data/waterys/rfc/) and `.tb itemscan` says what this server and this bot make of them.
#include "host/TbH3.h"
#include "TbBotMgr.h"
#include "host/TbEngineBrain.h"
#include "host/TbItemTemplateHelpers.h"
#include "host/TbLootHelpers.h"
#include "host/cmd/TbReplacePure.h"
#include "host/cmd/TbStartOutfit.h"
#include "host/cmd/TbTestTargetPure.h"
#include "runtime/ReplacedGear.h"

#include "Bag.h"
#include "DB2Stores.h"
#include "Chat.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QuestDef.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "WorldSession.h"

#include <algorithm>
#include <cstdlib>
#include <vector>
#include <map>
#include <set>

namespace TortoiseBots
{
namespace h3
{
namespace
{
constexpr size_t MaxIds = 40;

// One piece a replace threw away: what the log line and the command reply name.
struct DestroyedPiece
{
    uint32 entry = 0;
    std::string guid;
    std::string reason;
};

// The core's InventoryResult by name (ItemDefines.h:24-140); the ones a gear check can meet, the number for the rest.
std::string ResultName(InventoryResult result)
{
    switch (result)
    {
#define TB_R(x) case x: return #x
        TB_R(EQUIP_ERR_OK);
        TB_R(EQUIP_ERR_CANT_EQUIP_LEVEL_I);
        TB_R(EQUIP_ERR_CANT_EQUIP_SKILL);
        TB_R(EQUIP_ERR_WRONG_SLOT);
        TB_R(EQUIP_ERR_BAG_FULL);
        TB_R(EQUIP_ERR_PROFICIENCY_NEEDED);
        TB_R(EQUIP_ERR_NO_SLOT_AVAILABLE);
        TB_R(EQUIP_ERR_CANT_EQUIP_EVER);
        TB_R(EQUIP_ERR_2HANDED_EQUIPPED);
        TB_R(EQUIP_ERR_2HSKILLNOTFOUND);
        TB_R(EQUIP_ERR_ITEM_MAX_COUNT);
        TB_R(EQUIP_ERR_NOT_EQUIPPABLE);
        TB_R(EQUIP_ERR_CANT_SWAP);
        TB_R(EQUIP_ERR_ITEM_NOT_FOUND);
        TB_R(EQUIP_ERR_NOT_OWNER);
        TB_R(EQUIP_ERR_GENERIC_STUNNED);
        TB_R(EQUIP_ERR_PLAYER_DEAD);
        TB_R(EQUIP_ERR_CLIENT_LOCKED_OUT);
        TB_R(EQUIP_ERR_INV_FULL);
        TB_R(EQUIP_ERR_NOT_IN_COMBAT);
        TB_R(EQUIP_ERR_CANT_EQUIP_RANK);
        TB_R(EQUIP_ERR_CANT_EQUIP_REPUTATION);
        TB_R(EQUIP_ERR_ITEM_UNIQUE_EQUIPPABLE);
        TB_R(EQUIP_ERR_ITEM_COOLDOWN);
        TB_R(EQUIP_ERR_CANT_EQUIP_NEED_TALENT);
        TB_R(EQUIP_ERR_SHAPESHIFT_FORM_CANNOT_EQUIP);
        TB_R(EQUIP_ERR_CANT_USE_ITEM);
#undef TB_R
        default:
            return "inventory-result-" + std::to_string(unsigned(result));
    }
}

// Digits only (target::ParseIdWord): strtoul used to take "-1" (wrapping to 4294967295, "all" for removeitem), "+3" and " 5". Used by learn, equip and
// removeitem, which now refuse those words. additem does not use this: it takes the core's command parser (TbScripts.cpp:888).
bool ParseId(std::string const& word, uint32& out)
{
    return target::ParseIdWord(word, out);
}

// The bot named by the first word: an in-world host bot.
Player* BotArg(ChatHandler* handler, Words const& args, char const* cmd)
{
    if (args.w.empty())
    {
        Fail(handler, args, cmd, "missing-bot", "name the bot first");
        return nullptr;
    }
    Player* bot = FindOnline(args.w[0]);
    if (!bot)
    {
        Fail(handler, args, cmd, "no-such-player", args.w[0] + " is not in the world");
        return nullptr;
    }
    if (!IsHostBot(bot))
    {
        Fail(handler, args, cmd, "not-a-bot", args.w[0] + " is not a logged-in host bot");
        return nullptr;
    }
    return bot;
}

// TB-1: the character `.tb learn`/`.tb equip`/`.tb removeitem`/`.tb unequip` change: a host bot, or the sender's own character, never another
// real player. A first word that is already the command's own leading argument (`IsIdWord` by default, or `noNameFirst` on lower-cased text when
// given) means no name was given, and then the command means the sender's character.
Player* TargetArg(ChatHandler* handler, Words const& args, char const* cmd, size_t& start,
                  bool (*noNameFirst)(std::string_view) = nullptr)
{
    start = 1;
    if (args.w.empty())
    {
        Fail(handler, args, cmd, "missing-bot", "name a host bot, or give an id with no name to act on your own character");
        return nullptr;
    }
    std::string const lower = noNameFirst ? Lower(args.w[0]) : std::string();
    if (noNameFirst ? noNameFirst(lower) : target::IsIdWord(args.w[0]))
        start = 0;
    std::string code, detail;
    Player* player = ResolveTestTarget(handler, start == 0 ? std::string_view() : std::string_view(args.w[0]), code, detail);
    if (!player)
        Fail(handler, args, cmd, code, detail);
    return player;
}

bool Ids(ChatHandler* handler, Words const& args, char const* cmd, size_t from, std::vector<uint32>& ids)
{
    if (args.w.size() <= from)
        return Fail(handler, args, cmd, "missing-argument", "give at least one id");
    if (args.w.size() - from > MaxIds)
        return Fail(handler, args, cmd, "too-many", "at most " + std::to_string(MaxIds) + " ids per command");
    for (size_t i = from; i < args.w.size(); ++i)
    {
        uint32 id = 0;
        if (!ParseId(args.w[i], id))
            return Fail(handler, args, cmd, "bad-id", args.w[i]);
        ids.push_back(id);
    }
    return true;
}

// The item objectives of every quest still in the character's log (incomplete, complete, failed): the required items `.tb equip replace` may not
// destroy. The quest log is the core's own map (Player::getQuestStatusMap), a rewarded quest is not in it.
std::vector<replace::ActiveObjective> ActiveItemObjectives(Player* player)
{
    std::vector<replace::ActiveObjective> objectives;
    for (auto const& logged : player->getQuestStatusMap())
    {
        QuestStatus const status = logged.second.Status;
        if (status != QUEST_STATUS_INCOMPLETE && status != QUEST_STATUS_COMPLETE && status != QUEST_STATUS_FAILED)
            continue;
        Quest const* quest = sObjectMgr->GetQuestTemplate(logged.first);
        if (!quest)
            continue;
        for (QuestObjective const& objective : quest->GetObjectives())
            if (objective.Type == QUEST_OBJECTIVE_ITEM)
                objectives.push_back({int(objective.Type), objective.ObjectID});
    }
    return objectives;
}

// An instance of `entry` the character wears: an equipment or profession slot (ItemSearchLocation::Equipment) or an equipped bag / the
// reagent bag (bag 0 slots 30..34). A worn bag is not a bag stack, so the bag-copy rule never sees it; the id form must not create a
// second one either.
Item* WornCopy(Player* bot, uint32 entry)
{
    if (Item* worn = bot->GetItemByEntry(entry, ItemSearchLocation::Equipment))
        return worn;
    for (uint8 slot = INVENTORY_SLOT_BAG_START; slot < REAGENT_BAG_SLOT_END; ++slot)
        if (Item* worn = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            if (worn->GetEntry() == entry)
                return worn;
    return nullptr;
}

// The bag instance of `entry` the id form wears, chosen by the pure rule target::FindBagCopy over the instances the character holds: the
// backpack, the worn bags and the reagent bag, never an equipped, banked, keyring or child-equipment piece.
Item* BagCopy(Player* bot, uint32 entry)
{
    uint8 const backpackSlots = uint8(bot->GetInventorySlotCount());
    std::vector<Item*> items;
    std::vector<target::HeldItem> held;
    auto visit = [&](Item* item)
    {
        if (item->GetEntry() != entry)
            return ItemSearchCallbackResult::Continue;
        items.push_back(item);
        held.push_back({item->GetEntry(), item->GetBagSlot(), item->GetSlot(), item->IsInTrade()});
        return ItemSearchCallbackResult::Continue;
    };
    bot->ForEachItem(ItemSearchLocation::Inventory, visit);
    bot->ForEachItem(ItemSearchLocation::ReagentBank, visit);
    int const chosen = target::FindBagCopy(held, entry, backpackSlots);
    return chosen >= 0 ? items[size_t(chosen)] : nullptr;
}
}

// ---- `.tb learn <bot> <spell id>... [#token]` ----
// The core's own learn path (the one `.learn` takes, cs_learn.cpp:81-109): SpellMgr::IsSpellValid, then Player::LearnSpell (Player.h:2053). An id the
// core does not know is refused. No rank chain is added: every id is asked for by name.

bool HandleLearn(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "learn"))
        return false;
    size_t start = 1;
    Player* bot = TargetArg(handler, args, "learn", start);
    if (!bot)
        return false;
    std::vector<uint32> ids;
    if (!Ids(handler, args, "learn", start, ids))
        return false;

    uint32 learned = 0;
    Reply reply(handler, args, "learn");
    reply.Begin();
    for (uint32 id : ids)
    {
        std::string result;
        SpellInfo const* info = sSpellMgr->GetSpellInfo(id, DIFFICULTY_NONE);
        if (!info)
            result = "unknown";
        else if (!SpellMgr::IsSpellValid(info, bot, false))
            result = "invalid";
        else if (bot->HasSpell(id))
            result = "known";
        else
        {
            bot->LearnSpell(id, false);
            result = bot->HasSpell(id) ? "learned" : "not-learned";
            if (result == "learned")
                ++learned;
        }
        Rec rec("learn");
        rec.S("bot", bot->GetName()).N("spell", id).S("result", result).S("name", info && info->SpellName ? info->SpellName->Str[LOCALE_enUS] : "");
        reply.Line(rec);
    }
    Rec end("learn");
    end.S("bot", bot->GetName()).N("learned", learned);
    reply.End(end);
    return true;
}

// ---- `.tb equip [<character>] guid <guid>` ----
// Wears an exact instance out of the bags: the GUID low part `.tb additem` prints in created= (decimal), or the 32-hex GUID text, and the piece
// must lie in the target's bags (the backpack, a worn bag or the reagent bag: `.tb removeitem`'s rule). The core's own calls do the work:
// Player::CanEquipItem with swap = true names the slot (a free one of the item's type first, else the lowest item level one) and the real refusal
// (class, level, skill, unique, combat, two-hand and off-hand rules), then Player::SwapItem (the call of a client's equip click, the one the item
// form uses) puts the instance on and the piece it displaces into the bags. Nothing is destroyed. The displaced piece and, for a two-hander into
// the main hand, the off hand are remembered by GUID before the swap (SwapItem's StoreItem may merge a stack, which frees the moved Item) and
// re-resolved after it, so the answer names the instance now worn (worn=) and the displaced ones with the bag slot they landed in. That is what
// lets a caller put the bot's own piece back by GUID at teardown.

// One instance the answer names: its GUID low part and, once it is in the bags, where it lies.
struct DisplacedPiece
{
    std::string guid;
    int bag = -1;
    int slot = -1;
};

// The one record the guid form answers: what happened, the instance worn, the displaced pieces and why.
struct EquipAnswer
{
    char const* result = "refused";
    std::string why;
    int slot = -1;
    int code = -1;
    std::string worn;
    DisplacedPiece displaced;
    DisplacedPiece offhand;
    std::string notes;
};

bool EquipBagInstance(ChatHandler* handler, Words const& args, Player* bot, size_t start)
{
    if (args.w.size() <= start + 1)
        return Fail(handler, args, "equip", "missing-argument", ".tb equip [<character>] guid <item guid>");
    if (args.w.size() > start + 2)
        return Fail(handler, args, "equip", "unexpected-argument", args.w[start + 2]);
    std::string const& word = args.w[start + 1];
    ObjectGuid instance;
    uint64 counter = 0;
    if (target::ParseGuidCounterWord(word, counter))
        instance = ObjectGuid::Create<HighGuid::Item>(counter);
    else if (!ParseGuidText(word, instance) || !instance.IsItem())
        return Fail(handler, args, "equip", "bad-guid", word);
    counter = instance.GetCounter();

    Item* const bagged = bot->GetItemByGuid(instance);
    uint32 const entry = bagged ? bagged->GetEntry() : 0;
    ItemTemplate const* const proto = bagged ? bagged->GetTemplate() : nullptr;
    std::string const name = proto ? proto->GetName(LOCALE_enUS) : std::string();

    Reply reply(handler, args, "equip");
    auto const say = [&](EquipAnswer const& answer)
    {
        Rec rec("equip");
        rec.S("bot", bot->GetName()).S("guid", std::to_string(counter));
        if (entry)
            rec.N("item", entry);
        if (!name.empty())
            rec.S("name", name);
        rec.S("result", answer.result);
        if (answer.slot >= 0)
            rec.N("slot", answer.slot);
        rec.S("why", answer.why);
        if (answer.code >= 0)
            rec.N("code", answer.code);
        if (!answer.worn.empty())
            rec.S("worn", answer.worn);
        if (!answer.displaced.guid.empty())
        {
            rec.S("displaced", answer.displaced.guid);
            if (answer.displaced.bag >= 0)
                rec.N("displaced_bag", answer.displaced.bag).N("displaced_slot", answer.displaced.slot);
        }
        if (!answer.offhand.guid.empty())
        {
            rec.S("displaced_offhand", answer.offhand.guid);
            if (answer.offhand.bag >= 0)
                rec.N("displaced_offhand_bag", answer.offhand.bag).N("displaced_offhand_slot", answer.offhand.slot);
        }
        if (!answer.notes.empty())
            rec.S("note", answer.notes);
        reply.Begin();
        reply.Line(rec);
        reply.End(Rec("equip").S("bot", bot->GetName()));
    };
    if (!bagged)
    {
        say({ .why = "no-such-item" });
        return true;
    }
    // A trade window blocks the move, accepted or not: TradeData::SetItem records an offered GUID without setting Item::IsInTrade (only
    // setAcceptTradeMode does, during acceptance), so IsBagStack alone lets a merely offered piece through and equipping it binds it for good.
    if (bot->GetTradeData())
    {
        say({ .why = "in-trade" });
        return true;
    }
    // Only the bags: an equipped, banked, keyring or child-equipment instance is never touched by a name (the bench equips a give's own copy).
    uint8 const backpackSlots = uint8(bot->GetInventorySlotCount());
    if (!target::IsBagStack(bagged->GetBagSlot(), bagged->GetSlot(), backpackSlots, bagged->IsInTrade()))
    {
        say({ .why = "not-in-bags" });
        return true;
    }
    uint16 dest = 0;
    InventoryResult result = bot->CanEquipItem(NULL_SLOT, dest, bagged, true);
    if (result != EQUIP_ERR_OK)
    {
        // A two-hander whose off hand has no bag room reads as EQUIP_ERR_CANT_SWAP: the missing space is the displaced off hand's, not the item's.
        bool const offhandInTheWay = result == EQUIP_ERR_CANT_SWAP && proto &&
            proto->GetInventoryType() == INVTYPE_2HWEAPON &&
            bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
        say({ .why = ResultName(result), .code = int(result),
              .notes = offhandInTheWay ? "offhand-has-no-bag-room" : std::string() });
        return true;
    }
    uint8 const slot = uint8(dest & 255);
    // The pieces the swap moves off the body: the one in the destination slot and, for a two-hander into the main hand, the off hand
    // (SwapItem's AutoUnequipOffhandIfNeed stores it in the bags). Only their GUIDs are kept: SwapItem stores the old piece with StoreItem,
    // which merges an equal stack and frees the moved Item, so a raw Item* would dangle. They are re-resolved after the swap.
    Item* const displacedItem = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
    ObjectGuid const displacedGuid = displacedItem ? displacedItem->GetGUID() : ObjectGuid::Empty;
    Item* const offhandItem = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
    ObjectGuid const offhandGuid = offhandItem ? offhandItem->GetGUID() : ObjectGuid::Empty;
    // The displaced piece must fit in the bags: the core's own store check, with the slot the incoming piece leaves counted as free (swap = true),
    // asked before anything moves so a refusal leaves the bot exactly as it was.
    if (displacedItem)
    {
        ItemPosCountVec room;
        InventoryResult const fits = bot->CanStoreItem(bagged->GetBagSlot(), bagged->GetSlot(), room, displacedItem, true);
        if (fits != EQUIP_ERR_OK)
        {
            bool const full = fits == EQUIP_ERR_INV_FULL || fits == EQUIP_ERR_BAG_FULL || fits == EQUIP_ERR_NO_SLOT_AVAILABLE;
            say({ .why = full ? std::string("bags-full") : ResultName(fits), .code = int(fits),
                  .notes = "no-room-for-the-displaced-piece" });
            return true;
        }
    }
    uint16 const from = bagged->GetPos();
    bot->SwapItem(from, dest);
    Item* const worn = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
    if (!worn || worn->GetGUID() != instance)
    {
        // The swap can still refuse after the checks above (a dead character, a child item that cannot move), and then nothing moved.
        say({ .why = "swap-failed", .notes = "item-stayed-in-bags" });
        return true;
    }
    EquipAnswer answer;
    answer.result = "equipped";
    answer.slot = int(slot);
    answer.worn = std::to_string(worn->GetGUID().GetCounter());
    auto const locate = [&](ObjectGuid const& pieceGuid, DisplacedPiece& piece)
    {
        // Re-resolved by GUID: a piece the swap merged into an equal bag stack is in the bags all the same, only its GUID is gone.
        if (pieceGuid.IsEmpty())
            return true;
        Item* const pieceItem = bot->GetItemByGuid(pieceGuid);
        if (!pieceItem)
            return false;
        piece.guid = std::to_string(pieceGuid.GetCounter());
        piece.bag = pieceItem->GetBagSlot();
        piece.slot = pieceItem->GetSlot();
        if (!Player::IsInventoryPos(pieceItem->GetBagSlot(), pieceItem->GetSlot()))
        {
            if (!answer.notes.empty())
                answer.notes += ';';
            answer.notes += "displaced-outside-the-bags";
        }
        else
            tbhost::loot::NoteBagItem(bot, pieceGuid);   // the swap put it in the bags, not a pickup: no item push, no equip upgrades
        return true;
    };
    if (!locate(displacedGuid, answer.displaced))
        answer.notes = "displaced-merged";
    // The off hand is named only when the swap really took it off the body (a two-hander; a main-hand two-hander under Titan Grip keeps it), never
    // merely because the piece was there: compare the slot after the swap instead of repeating the core's off-hand rules.
    Item* const offhandAfter = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
    bool const offhandMoved = slot != EQUIPMENT_SLOT_OFFHAND && !offhandGuid.IsEmpty() &&
        (!offhandAfter || offhandAfter->GetGUID() != offhandGuid);
    if (offhandMoved && !locate(offhandGuid, answer.offhand))
    {
        // The off hand's room was checked with the item (CanEquipItem's two-hand branch), so a GUID that is gone was merged into an equal bag stack.
        if (!answer.notes.empty())
            answer.notes += ';';
        answer.notes += "offhand-merged";
    }
    say(answer);
    return true;
}

// ---- `.tb equip <bot> <item id> [replace] [#token]` ----
// The item the character already owns: a copy it wears is left alone (`note=already-worn`), except a ring or trinket whose other slot is
// free (the second copy goes there), a copy in the bags is worn from there through the core's own calls (Player::CanEquipItem with swap = true
// names the slot, Player::SwapItem is the call of a client's equip click and moves the piece it displaces into the bags), and only a character
// that owns neither creates one (Player::CanEquipNewItem with swap = true, so a worn piece does not make the item read as unwearable, then
// Player::EquipNewItem into a free slot; when every slot of the item's type is taken the created item goes to the bags and Player::SwapItem
// puts it on). A two-hander releases the off hand and asks the core again, both for a created instance and for a bag copy. With `replace` a
// displaced piece the equipment makes disposable (start-outfit gear, or poor quality) is destroyed instead of kept, only a single item (a stack
// stays in the bags, named in `note`), found again by GUID after the swap, only once the incoming piece is confirmed in the slot; a quest item
// is never destroyed (TbReplacePure.h). The log line names a destroy and the record lists it.

bool HandleEquip(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "equip"))
        return false;
    size_t start = 1;
    Player* bot = TargetArg(handler, args, "equip", start, target::IsEquipWord);
    if (!bot)
        return false;
    if (args.w.size() > start && Lower(args.w[start]) == "guid")
        return EquipBagInstance(handler, args, bot, start);
    uint32 item = 0;
    if (args.w.size() <= start || !ParseId(args.w[start], item))
        return Fail(handler, args, "equip", "missing-argument", ".tb equip <character> <item id> [replace] | guid <guid>");
    bool const replace = args.w.size() > start + 1 && Lower(args.w[start + 1]) == "replace";
    if (args.w.size() > start + 1 && !replace)
        return Fail(handler, args, "equip", "unexpected-argument", args.w[start + 1]);

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(item);
    Reply reply(handler, args, "equip");
    // One equip record: the item, the core's answer, the slot or the reason, and what a replace threw away; one line.
    auto const say = [&](char const* result, std::string const& why, int slot = -1, int code = -1, char const* note = nullptr,
                         bool replaced = false, std::vector<DestroyedPiece> const* destroyed = nullptr)
    {
        Rec rec("equip");
        rec.S("bot", bot->GetName()).N("item", item);
        if (proto)
            rec.S("name", proto->GetName(LOCALE_enUS));
        rec.S("result", result);
        if (slot >= 0)
            rec.N("slot", slot);
        rec.S("why", why);
        if (code >= 0)
            rec.N("code", code);
        if (replaced)
            rec.B("replaced", true);
        if (destroyed && !destroyed->empty())
        {
            std::vector<std::vector<std::string>> rows;
            rows.reserve(destroyed->size());
            for (DestroyedPiece const& piece : *destroyed)
                rows.push_back({std::to_string(piece.entry), piece.guid, piece.reason});
            rec.N("destroyed", int64(destroyed->size())).LP("destroyed_item", rows);
        }
        if (note)
            rec.S("note", note);
        reply.Begin();
        reply.Line(rec);
        reply.End(Rec("equip").S("bot", bot->GetName()));
    };
    if (!proto)
    {
        say("refused", "unknown-item");
        return true;
    }
    // The same trade rule as the instance form: nothing moves while a window is open, and the two-hander path releases the off hand before the swap.
    if (bot->GetTradeData())
    {
        say("refused", "in-trade");
        return true;
    }

    // What the character already owns decides how the id form works: a worn copy is left alone (the item is already on), a bag copy is
    // worn from its bag slot (the core's swap, never a new instance), and only a character that owns neither creates one. Creating a
    // second copy is what left `.tb additem`'s item in the bags after every `.tb equip` (#788).
    Item* const wornCopy = WornCopy(bot, item);
    Item* const bagged = BagCopy(bot, item);
    // A ring or a trinket has two slots of its type: with one copy worn, the empty pair may still take a second one. The core's own free-slot
    // answer decides (swap = false names a free slot; EQUIP_ERR_NOT_EQUIPPABLE when none is left), and it probes the copy the command would
    // actually wear: a hypothetical new instance would count against the ownership limit that this very bag copy does not (one worn, one in
    // the bags, limit two). A unique item or a full pair stays worn.
    bool secondSlotFree = false;
    if (wornCopy && (proto->GetInventoryType() == INVTYPE_FINGER || proto->GetInventoryType() == INVTYPE_TRINKET))
    {
        uint16 dest = 0;
        InventoryResult const probe = bagged ? bot->CanEquipItem(NULL_SLOT, dest, bagged, false)
                                             : bot->CanEquipNewItem(NULL_SLOT, dest, item, false);
        secondSlotFree = probe == EQUIP_ERR_OK;
    }
    target::EquipSource const source = target::ChooseEquipSource(wornCopy != nullptr, bagged ? 0 : -1, secondSlotFree);
    if (source == target::EquipSource::AlreadyWorn)
    {
        say("equipped", "", int(wornCopy->GetSlot()), -1, "already-worn");
        return true;
    }
    uint16 const offhandPos = (uint16(INVENTORY_SLOT_BAG_0) << 8) | EQUIPMENT_SLOT_OFFHAND;
    uint16 const mainhandPos = (uint16(INVENTORY_SLOT_BAG_0) << 8) | EQUIPMENT_SLOT_MAINHAND;
    // The piece the swap takes off the main hand must pass the core's own unequip gate and still fit in the bags, with the slot the incoming
    // piece leaves counted free. Both are checked before an off hand leaves the body, so a swap the core would refuse does not move gear.
    auto const mainhandFits = [&](Item* incoming)
    {
        Item* const displaced = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND);
        if (!displaced)
            return InventoryResult(EQUIP_ERR_OK);
        InventoryResult const unequip = bot->CanUnequipItem(mainhandPos, true);
        if (unequip != EQUIP_ERR_OK)
            return unequip;
        ItemPosCountVec room;
        return bot->CanStoreItem(incoming->GetBagSlot(), incoming->GetSlot(), room, displaced, true);
    };
    // A main-hand two-hander makes the core reserve bag space for the off hand it displaces; that off hand is part of this swap, so it is
    // moved first (bags, then mailbox, never destroyed: only `replace`, after the swap, may destroy a displaced piece) and the check retried.
    // The bag copy needs the retry as much as a created instance: with full bags, CanEquipItem's two-hand branch answers EQUIP_ERR_CANT_SWAP
    // for the worn off hand's missing room.
    auto const checkEquip = [&](Item* piece, uint16& dest)
    {
        InventoryResult result = piece ? bot->CanEquipItem(NULL_SLOT, dest, piece, true)
                                       : bot->CanEquipNewItem(NULL_SLOT, dest, item, true);
        if (result != EQUIP_ERR_CANT_SWAP || proto->GetInventoryType() != INVTYPE_2HWEAPON)
            return result;
        Item* const off = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
        // Only the off hand's missing bag room is this swap's to solve: a refusal of the core's own unequip gate (combat, arena, charm) or a
        // dead character leaves the pair alone instead of taking the off hand off the body for a swap that cannot happen.
        if (!off || !bot->IsAlive() || bot->CanUnequipItem(offhandPos, false) != EQUIP_ERR_OK)
            return result;
        // A created instance has no bag slot yet: the create path stages it and calls back in before the off hand may move. A bag copy knows
        // the slot it leaves, so the main-hand piece is preflighted with that room counted.
        if (!piece && bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND))
            return result;
        if (piece)
        {
            InventoryResult const fits = mainhandFits(piece);
            if (fits != EQUIP_ERR_OK)
                return fits;
        }
        KeepReplacedItem(bot, off);
        return piece ? bot->CanEquipItem(NULL_SLOT, dest, piece, true)
                     : bot->CanEquipNewItem(NULL_SLOT, dest, item, true);
    };
    // Remembered before the check: the retry above can release the off hand before the swap, and the swap itself can move it. The record's
    // bookkeeping (item-push memo, host-moved set, `replace`) then still knows which piece left the body.
    Item const* const offhandBefore = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
    ObjectGuid const offhandBeforeGuid = offhandBefore ? offhandBefore->GetGUID() : ObjectGuid::Empty;
    Item* fresh = source == target::EquipSource::BagCopy ? bagged : nullptr;
    if (!fresh)
    {
        // The core's own check, told that a worn piece does not stand in the way (swap = true, the same check `.tb itemscan` makes): it names
        // the slot the item goes to (a free one first when its type has several) and the real refusal (class, level, skill, combat). With
        // swap = false the core answers a taken single slot with EQUIP_ERR_NOT_EQUIPPABLE, not EQUIP_ERR_NO_SLOT_AVAILABLE: FindEquipSlot
        // finds no free slot before CanEquipItem reaches its NO_SLOT_AVAILABLE branch, so every piece the character already wears in that slot
        // read as unwearable.
        uint16 dest = 0;
        InventoryResult result = checkEquip(nullptr, dest);
        bool const offhandWorn = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND) != nullptr;
        bool const mainhandTaken = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND) != nullptr;
        if (result == EQUIP_ERR_CANT_SWAP && proto->GetInventoryType() == INVTYPE_2HWEAPON && offhandWorn && mainhandTaken)
        {
            // The off hand has no room and the main hand is taken: the core's gates are checked first (nothing is created for a swap the
            // pair refuses), then the new piece is staged in the backpack, so a full backpack refuses before the off hand leaves the body.
            // Last the displaced piece is preflighted, and only then does the off hand move. The final check below wears the staged piece
            // through the core's own swap.
            InventoryResult gate = !bot->IsAlive() ? EQUIP_ERR_PLAYER_DEAD : bot->CanUnequipItem(offhandPos, false);
            if (gate == EQUIP_ERR_OK && bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND))
                gate = bot->CanUnequipItem(mainhandPos, true);
            if (gate != EQUIP_ERR_OK)
            {
                say("refused", ResultName(gate), -1, int(gate));
                return true;
            }
            if (!bot->StoreNewItemInBestSlots(item, 1, ItemContext::NONE))
            {
                say("refused", "bags-full");
                return true;
            }
            fresh = bot->GetItemByEntry(item, ItemSearchLocation::Inventory);
            if (!fresh)
            {
                say("refused", "item-not-in-bags", -1, -1, "item left in bags");
                return true;
            }
            InventoryResult const fits = mainhandFits(fresh);
            if (fits != EQUIP_ERR_OK)
            {
                say("refused", ResultName(fits), -1, int(fits), "item left in bags");
                return true;
            }
            KeepReplacedItem(bot, bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND));
        }
        else
        {
            if (result != EQUIP_ERR_OK)
            {
                say("refused", ResultName(result), -1, int(result));
                return true;
            }
            uint8 const slot = uint8(dest & 255);
            if (!bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            {
                Item* worn = bot->EquipNewItem(dest, item, ItemContext::NONE, true);
                if (worn)
                    say("equipped", "", int(slot));
                else
                    say("refused", "core-returned-no-item");
                return true;
            }
            // The slot is taken: the new item goes to the bags and the core's own swap (the call of a client's equip click) puts it on and
            // the worn piece into the bags.
            if (!bot->StoreNewItemInBestSlots(item, 1, ItemContext::NONE))
            {
                say("refused", "bags-full");
                return true;
            }
            fresh = bot->GetItemByEntry(item, ItemSearchLocation::Inventory);
            if (!fresh)
            {
                say("refused", "item-not-in-bags", -1, -1, "item left in bags");
                return true;
            }
        }
    }
    uint16 swapDest = 0;
    InventoryResult result = checkEquip(fresh, swapDest);
    if (result != EQUIP_ERR_OK)
    {
        say("refused", ResultName(result), -1, int(result), "item left in bags");
        return true;
    }
    // The piece the swap will take off the destination slot. Only its GUID is kept: SwapItem stores the old piece with StoreItem, which merges
    // a stackable piece into an equal stack in the bags and frees the moved Item, so a raw Item* would dangle. It is re-resolved after the swap.
    // The off hand was remembered before the check (above): the swap, or the two-hander retry, moves it.
    Item const* const displacedItem = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, uint8(swapDest & 255));
    ObjectGuid const displacedGuid = displacedItem ? displacedItem->GetGUID() : ObjectGuid::Empty;
    Player* const sender = SenderPlayer(handler);
    bool const mayDestroy = replace && replace::MayDestroyReplacedItem(IsHostBot(bot),
        !handler->GetSession() || handler->GetSession()->GetSecurity() >= SEC_GAMEMASTER, sender && (sender == bot));
    bot->SwapItem(fresh->GetPos(), swapDest);
    Item* worn = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, uint8(swapDest & 255));
    bool const equipped = worn && worn->GetEntry() == item;
    if (equipped)
    {
        // The pieces the swap took off the body are the host's own move, not a pickup: without this the poll announces one and the bot's
        // AI runs equip upgrades on the piece it was just wearing.
        tbhost::loot::NoteBagItem(bot, displacedGuid);
        tbhost::loot::NoteBagItem(bot, offhandBeforeGuid);
        std::vector<replace::ActiveObjective> const activeItems = ActiveItemObjectives(bot);
        std::vector<DestroyedPiece> destroyed;
        std::string kept;   // a disposable stack that was left in the bags, named in the record
        auto const dropIfDisposable = [&](ObjectGuid const& guid)
        {
            if (guid.IsEmpty() || !mayDestroy)
                return;
            // Re-resolved by GUID after the swap: a piece the swap merged into a bag stack is gone and nothing is destroyed.
            Item* const piece = bot->GetItemByGuid(guid);
            if (!piece)
                return;
            ItemTemplate const* oldProto = piece->GetTemplate();
            if (!oldProto)
                return;
            // A quest item by class, by bonding or by the quest it starts, or a required item of a quest the character still has, is never
            // destroyed: it goes to the bags (TbReplacePure.h).
            bool const questItem = replace::IsQuestItem(piece->GetEntry(), oldProto->GetClass() == ITEM_CLASS_QUEST,
                oldProto->GetBonding() == BIND_QUEST, oldProto->GetStartQuest() != 0, activeItems);
            replace::Disposable const why = replace::DisposableReason(equipped,
                replace::StartOutfitItem(bot, piece->GetEntry()), oldProto->GetQuality(), questItem, piece->IsNotEmptyBag());
            // Only a piece that really moved into the bags (never the one just equipped), and only a single item: a stack stays in the bags.
            replace::Fate const fate = replace::DisplacedFate(true, Player::IsInventoryPos(piece->GetBagSlot(), piece->GetSlot()),
                piece->GetGUID() == worn->GetGUID(), piece->GetCount(), why);
            if (fate == replace::Fate::KeepStack)
            {
                TC_LOG_INFO("tortoisebots", "TestKit: .tb equip kept {} x{} ({}) of {} ({}) in the bags: disposable ({}) but a stack of more than one",
                    piece->GetEntry(), piece->GetCount(), piece->GetGUID().ToString(), bot->GetName(), bot->GetGUID().ToString(),
                    replace::ReasonName(why));
                if (!kept.empty())
                    kept += ';';
                kept += "kept-stack:" + std::to_string(piece->GetEntry()) + "x" + std::to_string(piece->GetCount()) + " in bags";
                return;
            }
            if (fate != replace::Fate::Destroy)
                return;
            destroyed.push_back({piece->GetEntry(), piece->GetGUID().ToString(), replace::ReasonName(why)});
            // One durable line per destroy: what left the character, whose it was, and why it was not worth a bag slot.
            TC_LOG_INFO("tortoisebots", "TestKit: .tb equip destroyed {} x{} ({}) of {} ({}): the replaced piece is {}",
                piece->GetEntry(), piece->GetCount(), piece->GetGUID().ToString(), bot->GetName(), bot->GetGUID().ToString(),
                replace::ReasonName(why));
            bot->DestroyItem(piece->GetBagSlot(), piece->GetSlot(), true);
        };
        dropIfDisposable(displacedGuid);
        dropIfDisposable(offhandBeforeGuid);
        say("equipped", "", int(swapDest & 255), -1, kept.empty() ? nullptr : kept.c_str(), true, &destroyed);
    }
    else
        say("refused", "swap-failed", -1, -1, "item left in bags");
    return true;
}

// ---- `.tb removeitem [<character>] <item id> [count] | guid <guid> [#token]` ----
// The inverse of `.tb additem`, in two forms. The id form takes up to `count` (no count = all) of the item out of the target's BAGS (backpack,
// the worn bags and the reagent bag), through the core's Item*-based Player::DestroyItemCount(Item*, uint32&, bool) (Player.h:1679: quest
// bookkeeping included). The stacks are collected first, by the pure rule target::IsBagStack (never equipped, bank, keyring, child-equipment,
// the worn bags themselves, nor a stack in an open trade), and only those Items are destroyed, so nothing outside the bags can be touched (the
// core's entry-based DestroyItemCount sweeps equipment and bank too).
// The guid form always names its character (a leading `guid` is a character name, never the sender keyword) and destroys exactly that instance,
// wherever it lies: worn (equipment slots 0..18, pure rule target::IsWornSlot) or in the bags (IsBagStack), through
// Player::DestroyItem(bag, slot, true), so the bot's own re-equip cannot race it (a wearer that would put the piece back has nothing to put
// back). An instance in the bank, the keyring, child equipment or an open trade is refused, and so is one the core protects from a player's own
// destroy (ITEM_FLAG_NO_USER_DESTROY); a worn piece keeps the core's unequip gate too (Player::CanUnequipItem, as `.tb unequip` does), and only
// the bag step is skipped.
// Only the item named is touched, so a quest item goes only when it is the one asked for. One record `removeitem bot=.. [guid=<low part>]
// item=<id> removed=<n> left=<n> [from=worn|bags]` (left = what the bags hold AFTER the removal, read again, not computed; an open-trade stack
// is still in its bag slot, so it counts in left but not in removed); errors are typed: missing-bot / no-such-player / not-a-bot / no-character /
// engine-not-built / missing-argument / bad-id / bad-guid / no-such-item / not-held / in-trade / protected / cannot-unequip / unknown-item /
// unexpected-argument.
// Persistence: like the core's own `.additem` (cs_misc.cpp HandleAddItemCommandHelper, which calls no save), the change is written by the next
// autosave or logout (DestroyItem marks the row removed); this test kit does not force a save, a crash before then brings the item back.

static_assert(target::kBagZero == INVENTORY_SLOT_BAG_0, "bag-stack rule: bag 0");
static_assert(target::kBagStart == INVENTORY_SLOT_BAG_START, "bag-stack rule: first worn bag");
static_assert(target::kReagentBagEnd == REAGENT_BAG_SLOT_END, "bag-stack rule: end of the reagent bag");
static_assert(target::kBackpackStart == INVENTORY_SLOT_ITEM_START, "bag-stack rule: backpack start");
static_assert(target::kEquipmentSlotEnd == EQUIPMENT_SLOT_END, "worn-slot rule: equipment slot end");

bool HandleRemoveItem(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "removeitem"))
        return false;
    size_t start = 1;
    Player* bot = TargetArg(handler, args, "removeitem", start);
    if (!bot)
        return false;
    if (args.w.size() <= start)
        return Fail(handler, args, "removeitem", "missing-argument", ".tb removeitem <character> <item id> [count] | guid <guid>");
    // Two forms. `guid <g>` names one instance (worn or in the bags); `<item id> [count]` names an entry and takes its bag stacks.
    // The guid form names its character: `guid` is read only after a name was resolved, so a character named Guid keeps meaning itself
    // (`.tb removeitem Guid 12345` is the bot Guid's item 12345, as before this form existed).
    bool const byGuid = Lower(args.w[start]) == "guid";
    uint32 item = 0;
    uint32 requested = 0;
    ObjectGuid guid;
    if (byGuid)
    {
        if (args.w.size() <= start + 1)
            return Fail(handler, args, "removeitem", "missing-argument", ".tb removeitem <character> guid <item guid>");
        if (args.w.size() > start + 2)
            return Fail(handler, args, "removeitem", "unexpected-argument", args.w[start + 2]);
        std::string const& word = args.w[start + 1];
        uint64 counter = 0;
        if (target::ParseGuidCounterWord(word, counter))
            guid = ObjectGuid::Create<HighGuid::Item>(counter);
        else if (!ParseGuidText(word, guid) || !guid.IsItem())
            return Fail(handler, args, "removeitem", "bad-guid", word);
    }
    else
    {
        if (!ParseId(args.w[start], item))
            return Fail(handler, args, "removeitem", "bad-id", args.w[start]);
        if (args.w.size() > start + 1 && !ParseId(args.w[start + 1], requested))
            return Fail(handler, args, "removeitem", "bad-id", args.w[start + 1]);
        if (args.w.size() > start + 2)
            return Fail(handler, args, "removeitem", "unexpected-argument", args.w[start + 2]);
        if (!sObjectMgr->GetItemTemplate(item))
            return Fail(handler, args, "removeitem", "unknown-item", args.w[start]);
    }

    // The exact stacks in the bags (pure rule target::IsBagStack). ForEachItem(Inventory) walks the backpack and the worn bags' contents, the
    // ReagentBank location walks the reagent bag's; the rule drops everything else it also returns (equipped bags, keyring slots).
    uint8 const backpackSlots = uint8(bot->GetInventorySlotCount());
    // removable: the stacks that may be destroyed (an open-trade stack is skipped); otherwise every matching stack still in a bag slot, trade included.
    auto collect = [&](bool removable)
    {
        std::vector<Item*> stacks;
        auto visit = [&](Item* it)
        {
            if (it->GetEntry() == item && target::IsBagStack(it->GetBagSlot(), it->GetSlot(), backpackSlots, removable && it->IsInTrade()))
                stacks.push_back(it);
            return ItemSearchCallbackResult::Continue;
        };
        bot->ForEachItem(ItemSearchLocation::Inventory, visit);
        bot->ForEachItem(ItemSearchLocation::ReagentBank, visit);
        return stacks;
    };
    auto total = [](std::vector<Item*> const& stacks)
    {
        uint32 sum = 0;
        for (Item* it : stacks)
            sum += it->GetCount();
        return sum;
    };

    if (byGuid)
    {
        Item* const held = bot->GetItemByGuid(guid);
        if (!held)
            return Fail(handler, args, "removeitem", "no-such-item", args.w[start + 1]);
        // The core protects a few items from a player's own destroy (the client's destroy handler refuses ITEM_FLAG_NO_USER_DESTROY);
        // the test kit keeps that rule for an instance it names, worn or bagged.
        ItemTemplate const* const heldProto = held->GetTemplate();
        if (heldProto && heldProto->HasFlag(ITEM_FLAG_NO_USER_DESTROY))
            return Fail(handler, args, "removeitem", "protected", args.w[start + 1]);
        uint8 const bag = held->GetBagSlot();
        uint8 const slot = held->GetSlot();
        // A piece in an open trade is never destroyed: the core flags one only while the offer is accepted, so the window itself guards
        // it, as in `.tb equip` and `.tb unequip`. Nothing moves, so a window left open by a caller is not the destroy's business elsewhere.
        if (held->IsInTrade() || bot->GetTradeData())
            return Fail(handler, args, "removeitem", "in-trade", args.w[start + 1]);
        // Worn gear (the equipment slots) or a bag stack; the bank, the keyring, child equipment and the worn-bag slots are not the target.
        bool const worn = target::IsWornSlot(bag, slot);
        if (!worn && !target::IsBagStack(bag, slot, backpackSlots, false))
            return Fail(handler, args, "removeitem", "not-held", args.w[start + 1]);
        if (worn)
        {
            // The same gate `.tb unequip` uses: a piece the core will not let off the body (in combat, an arena match in progress, a charm,
            // its own loot window) is not destroyed either. Only the bag step is skipped, so nothing can put the piece back in between.
            InventoryResult const canRemove = bot->CanUnequipItem(held->GetPos(), false);
            if (canRemove != EQUIP_ERR_OK)
                return Fail(handler, args, "removeitem", "cannot-unequip", ResultName(canRemove));
        }
        item = held->GetEntry();
        uint32 const removed = held->GetCount();   // the whole instance, read before the destroy frees it
        bot->DestroyItem(bag, slot, true);
        uint32 const left = total(collect(false));
        Reply reply(handler, args, "removeitem");
        reply.Begin();
        reply.Line(Rec("removeitem").S("bot", bot->GetName()).S("guid", std::to_string(guid.GetCounter())).N("item", item)
            .N("removed", removed).N("left", left).S("from", worn ? "worn" : "bags"));
        reply.End(Rec("removeitem").S("bot", bot->GetName()));
        return true;
    }

    std::vector<Item*> const stacks = collect(true);
    uint32 const want = target::RemoveAmount(total(stacks), requested);
    uint32 remaining = want;
    for (Item* it : stacks)
    {
        if (!remaining)
            break;
        bot->DestroyItemCount(it, remaining, true);   // an Item* destroyed here is never read again; the other collected Items are separate objects
    }
    uint32 const removed = want - remaining;
    uint32 const left = total(collect(false));

    Reply reply(handler, args, "removeitem");
    reply.Begin();
    reply.Line(Rec("removeitem").S("bot", bot->GetName()).N("item", item).N("removed", removed).N("left", left));
    reply.End(Rec("removeitem").S("bot", bot->GetName()));
    return true;
}

// ---- `.tb unequip [<character>] guid <guid> [#token]` ----
// Takes exactly one worn instance off the body into the bags, named by the GUID low part `.tb additem` answers in created= (decimal), or by
// the 32-hex GUID text. The calls are the ones `.bot item ... unequip` makes (TbAddonInv.cpp): Player::CanUnequipItem, Player::CanStoreItem,
// then Player::RemoveItem and Player::StoreItem, so the core's own bag rules apply (the piece may merge into an equal stack in the bags, and
// then its GUID is gone: it is in the bags all the same). ONE record `unequip bot=.. guid=<low part> item=<id>
// result=<unequipped|refused> why=<empty|no-such-item|not-worn|in-trade|bags-full|EQUIP_ERR_...> [code=..] [bag=.. slot=..]`; errors are typed:
// missing-bot / no-such-player / not-a-bot / no-character / engine-not-built / missing-argument / unexpected-argument / bad-guid.

bool HandleUnequip(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "unequip"))
        return false;
    size_t start = 1;
    Player* bot = TargetArg(handler, args, "unequip", start, target::IsUnequipWord);
    if (!bot)
        return false;
    if (args.w.size() <= start || Lower(args.w[start]) != "guid" || args.w.size() <= start + 1)
        return Fail(handler, args, "unequip", "missing-argument", ".tb unequip [<character>] guid <item guid>");
    if (args.w.size() > start + 2)
        return Fail(handler, args, "unequip", "unexpected-argument", args.w[start + 2]);
    std::string const& word = args.w[start + 1];
    ObjectGuid guid;
    uint64 counter = 0;
    if (target::ParseGuidCounterWord(word, counter))
        guid = ObjectGuid::Create<HighGuid::Item>(counter);
    else if (!ParseGuidText(word, guid) || !guid.IsItem())
        return Fail(handler, args, "unequip", "bad-guid", word);
    counter = guid.GetCounter();

    Item* const worn = bot->GetItemByGuid(guid);
    uint32 const entry = worn ? worn->GetEntry() : 0;
    Reply reply(handler, args, "unequip");
    auto const say = [&](char const* result, std::string const& why, int bag = -1, int slot = -1, int code = -1)
    {
        Rec rec("unequip");
        rec.S("bot", bot->GetName()).S("guid", std::to_string(counter));
        if (entry)
            rec.N("item", entry);
        rec.S("result", result);
        if (bag >= 0)
            rec.N("bag", bag).N("slot", slot);
        rec.S("why", why);
        if (code >= 0)
            rec.N("code", code);
        reply.Begin();
        reply.Line(rec);
        reply.End(Rec("unequip").S("bot", bot->GetName()));
    };
    if (!worn)
    {
        say("refused", "no-such-item");
        return true;
    }
    if (!Player::IsEquipmentPos(worn->GetBagSlot(), worn->GetSlot()))
    {
        say("refused", "not-worn");
        return true;
    }
    // The same trade rule as `.tb equip`: an off-body move never races a trade window, where a merely offered piece is still unflagged.
    if (bot->GetTradeData())
    {
        say("refused", "in-trade");
        return true;
    }
    InventoryResult result = bot->CanUnequipItem(worn->GetPos(), false);
    if (result != EQUIP_ERR_OK)
    {
        say("refused", ResultName(result), -1, -1, int(result));
        return true;
    }
    ItemPosCountVec dest;
    result = bot->CanStoreItem(NULL_BAG, NULL_SLOT, dest, worn, false);
    if (result != EQUIP_ERR_OK)
    {
        // The common refusal is no bag space; anything else keeps the core's own name (a bag that still holds items, a wrong bag type).
        bool const full = result == EQUIP_ERR_INV_FULL || result == EQUIP_ERR_BAG_FULL;
        say("refused", full ? "bags-full" : ResultName(result), -1, -1, int(result));
        return true;
    }
    if (dest.empty())
    {
        say("refused", "bags-full");
        return true;
    }
    uint16 const to = dest.front().pos;
    uint8 const fromBag = worn->GetBagSlot();
    uint8 const fromSlot = worn->GetSlot();
    bot->RemoveItem(fromBag, fromSlot, true);
    bot->StoreItem(dest, worn, true);
    // The store may merge the piece into an equal stack (the instance's GUID is then gone) or move it into a free slot; only a piece the
    // bags did not take, still on the body, is a refusal.
    Item* const after = bot->GetItemByGuid(guid);
    if (after && Player::IsEquipmentPos(after->GetBagSlot(), after->GetSlot()))
        say("refused", "unequip-failed");
    else
    {
        // This move is the host's own, not a pickup: the item-push poll must not announce it, or a commanded bot runs equip upgrades and
        // puts the piece straight back on.
        tbhost::loot::NoteBagItem(bot, guid);
        say("unequipped", "", int(to >> 8), int(to & 255));
    }
    return true;
}

// ---- `.tb bags <character> [#token]` ----
// The GM's view of what fills a test character's bags (#827): one line per bag stack (item id, name, count, quality, soulbound) and an end
// record with the free and total bag slots. The backpack and the bag slots only (never the equipment, the bank or the keyring): the same stacks
// `.tb removeitem` may take. The target is the test kit's (TB-1): a host bot, or the sender's own character. Read-only.

bool HandleBags(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "bags"))
        return false;
    size_t start = 1;
    Player* bot = TargetArg(handler, args, "bags", start);
    if (!bot)
        return false;
    if (args.w.size() > start)
        return Fail(handler, args, "bags", "unexpected-argument", args.w[start]);

    uint8 const backpackSlots = uint8(bot->GetInventorySlotCount());
    std::vector<Item*> stacks;
    auto visit = [&](Item* it)
    {
        if (target::IsBagStack(it->GetBagSlot(), it->GetSlot(), backpackSlots, false))
            stacks.push_back(it);
        return ItemSearchCallbackResult::Continue;
    };
    bot->ForEachItem(ItemSearchLocation::Inventory, visit);

    // Free and total slots: the backpack, then the bag slots of every equipped bag.
    uint32 freeSlots = 0;
    uint32 totalSlots = backpackSlots;
    for (uint32 slot = INVENTORY_SLOT_ITEM_START; slot < uint32(INVENTORY_SLOT_ITEM_START) + backpackSlots; ++slot)
        if (!bot->GetItemByPos(INVENTORY_SLOT_BAG_0, uint8(slot)))
            ++freeSlots;
    for (uint8 bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
    {
        if (Bag* const bag = bot->GetBagByPos(bagSlot))
        {
            freeSlots += bag->GetFreeSlots();
            totalSlots += bag->GetBagSize();
        }
    }

    Reply reply(handler, args, "bags");
    reply.Begin();
    for (Item* const stack : stacks)
    {
        ItemTemplate const* const proto = stack->GetTemplate();
        Rec rec("bags");
        rec.S("bot", bot->GetName()).N("item", stack->GetEntry())
           .S("name", proto ? proto->GetName(LOCALE_enUS) : std::string())
           .N("count", stack->GetCount()).N("quality", proto ? proto->GetQuality() : 0)
           .B("soulbound", stack->IsSoulBound());
        reply.Line(rec);
    }
    Rec end("bags");
    end.S("bot", bot->GetName()).N("free", freeSlots).N("total", totalSlots);
    reply.End(end);
    return true;
}

// ---- `.tb itemscan <bot> <item id>... [#token]` ----
// For each id: whether the item exists on this server (ObjectMgr::GetItemTemplate), how many the bot has on it (Player::GetItemCount: its worn
// pieces and everything in its bags, never bank storage) and whether THIS bot could equip it now, by the core's own check with swap = true (an
// occupied slot does not count against it): Player::CanEquipNewItem (class, level, skill, slot, combat). Nothing is created or changed (the check
// makes a temporary item and deletes it).

bool HandleItemScan(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "itemscan"))
        return false;
    Player* bot = BotArg(handler, args, "itemscan");
    if (!bot)
        return false;
    std::vector<uint32> ids;
    if (!Ids(handler, args, "itemscan", 1, ids))
        return false;

    uint32 exist = 0, can = 0;
    Reply reply(handler, args, "itemscan");
    reply.Begin();
    for (uint32 id : ids)
    {
        Rec rec("itemscan");
        rec.S("bot", bot->GetName()).N("item", id);
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(id);
        if (!proto)
        {
            rec.B("exists", false);
            reply.Line(rec);
            continue;
        }
        ++exist;
        uint16 dest = 0;
        InventoryResult const result = bot->CanEquipNewItem(NULL_SLOT, dest, id, true);
        bool const ok = result == EQUIP_ERR_OK;
        if (ok)
            ++can;
        rec.B("exists", true).S("name", proto->GetName(LOCALE_enUS)).P("class", {std::to_string(proto->GetClass()), std::to_string(proto->GetSubClass())});
        rec.N("inv", bot->GetItemCount(id, false)).N("type", unsigned(proto->GetInventoryType())).N("req", proto->GetBaseRequiredLevel()).N("quality", proto->GetQuality()).N("ilvl", proto->GetBaseItemLevel());
        rec.B("canequip", ok);
        if (ok)
            rec.N("slot", unsigned(dest & 255));
        rec.S("why", ok ? std::string() : ResultName(result));
        AppendItemScanEngine(bot, id, rec);
        reply.Line(rec);
    }
    Rec end("itemscan");
    end.S("bot", bot->GetName()).N("exist", exist).N("canequip", can);
    reply.End(end);
    return true;
}

// ---- `.tb statcensus [#token]` ----
// One-pass census of ItemStatType ids across all loaded item templates.

bool HandleStatCensus(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "statcensus"))
        return false;
    if (!args.w.empty())
        return Fail(handler, args, "statcensus", "unexpected-argument", args.w[0]);

    struct StatStat
    {
        uint32 items = 0;
        int32 minVal = 0;
        int32 maxVal = 0;
        uint32 sampleItem = 0;
        std::string sampleName;
        int32 sampleVal = 0;
    };

    std::map<int32, StatStat> byId;
    uint32 templates = 0;
    uint32 withStats = 0;
    for (auto const& [entry, tpl] : sObjectMgr->GetItemTemplateStore())
    {
        ++templates;
        bool any = false;
        std::set<int32> seenOnItem;
        for (uint32 i = 0; i < MAX_ITEM_PROTO_STATS; ++i)
        {
            int32 const statVal = tbhost::GetBaseStatValue(&tpl, i);
            if (statVal == 0)
                continue;
            any = true;
            int32 const statType = int32(tpl.GetStatModifierBonusStat(i));
            StatStat& st = byId[statType];
            if (seenOnItem.insert(statType).second)
                ++st.items;
            if (st.sampleItem == 0)
            {
                st.minVal = statVal;
                st.maxVal = statVal;
                st.sampleItem = entry;
                st.sampleName = tpl.GetDefaultLocaleName();
                st.sampleVal = statVal;
            }
            else
            {
                st.minVal = std::min(st.minVal, statVal);
                st.maxVal = std::max(st.maxVal, statVal);
            }
        }
        if (any)
            ++withStats;
    }

    Reply reply(handler, args, "statcensus");
    reply.Begin();
    for (auto const& [id, st] : byId)
    {
        Rec rec("statcensus");
        rec.N("id", id).N("items", st.items).N("min", st.minVal).N("max", st.maxVal)
           .N("sample", st.sampleItem).S("samplename", st.sampleName).N("sampleval", st.sampleVal);
        reply.Line(rec);
    }
    Rec end("statcensus");
    end.N("templates", templates).N("with_stats", withStats).N("stat_ids", byId.size());
    reply.End(end);
    return true;
}
}
}
