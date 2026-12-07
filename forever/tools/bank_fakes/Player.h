#pragma once
#include "Item.h"
#include "Object.h"
#include "SharedDefines.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

class Creature;
class PlayerbotAI;

struct ItemPosCount
{
    ItemPosCount() = default;
    ItemPosCount(uint16_t pos, uint32_t count) : pos(pos), count(count) {}

    uint16_t pos = 0;
    uint32_t count = 0;
};
using ItemPosCountVec = std::vector<ItemPosCount>;

// A player with the bank the host word uses: the character bank is a set of tabs at BANK_SLOT_BAG_START..END, each a
// Bag holding the stored items (ForeverCore has no separate main-bank slot range), and the backpack at
// INVENTORY_SLOT_BAG_0 slots 35+. CanBankItem/BankItem/CanStoreItem/StoreItem/RemoveItem follow the core's
// ItemPosCountVec contract: pos is (bag << 8) | slot.
class Player : public WorldObject
{
public:
    std::string name;
    PlayerbotAI* ai = nullptr;
    bool inWorld = true;
    bool hasMap = true;
    bool hostileToCreatures = false;
    uint8_t bankTabCount = 1;
    int freeBankTabGrants = 0;
    uint16_t backpackSize = 16;
    Bag bankTabs[9];
    std::map<uint8_t, Item*> backpack;
    std::vector<std::string> whispers;

    std::string const& GetName() const { return name; }
    bool IsInWorld() const { return inWorld; }
    void* FindMap() const { return hasMap ? reinterpret_cast<void*>(1) : nullptr; }
    bool IsHostileTo(Creature const*) const { return hostileToCreatures; }
    uint8_t GetCharacterBankTabCount() const { return bankTabCount; }

    // The core's Player::GrantClassicFreeBankTab: the free character tab 0, never a paid tab.
    void GrantClassicFreeBankTab()
    {
        if (bankTabCount > 0)
            return;
        bankTabs[0].contents.assign(36, nullptr);
        bankTabCount = 1;
        ++freeBankTabGrants;
    }

    void Whisper(std::string const& text, Language, Player* to)
    {
        if (to)
            to->whispers.push_back(text);
    }

    Bag* GetBagByPos(uint8_t bag)
    {
        if (bag >= BANK_SLOT_BAG_START && bag < BANK_SLOT_BAG_END)
        {
            uint8_t const index = uint8_t(bag - BANK_SLOT_BAG_START);
            return index < bankTabCount ? &bankTabs[index] : nullptr;
        }
        return nullptr;
    }

    Item* GetItemByPos(uint8_t bag, uint8_t slot)
    {
        if (bag == INVENTORY_SLOT_BAG_0)
        {
            auto const it = backpack.find(slot);
            return it == backpack.end() ? nullptr : it->second;
        }
        if (Bag* tab = GetBagByPos(bag))
            return tab->GetItemByPos(slot);
        return nullptr;
    }

    InventoryResult CanBankItem(uint8_t, uint8_t, ItemPosCountVec& dest, Item* item, bool)
    {
        if (!item)
            return EQUIP_ERR_ITEM_NOT_FOUND;
        if (!bankTabCount)
            return EQUIP_ERR_NO_BANK_SLOT;
        Bag& tab = bankTabs[0];
        for (uint32_t index = 0; index < tab.GetBagSize(); ++index)
        {
            if (!tab.contents[index])
            {
                dest.assign(1, ItemPosCount(uint16_t((uint32_t(BANK_SLOT_BAG_START) << 8) | index), item->GetCount()));
                return EQUIP_ERR_OK;
            }
        }
        return EQUIP_ERR_NO_BANK_SLOT;
    }

    Item* BankItem(ItemPosCountVec const& dest, Item* item, bool) { return StoreAt(dest, item); }

    InventoryResult CanStoreItem(uint8_t, uint8_t, ItemPosCountVec& dest, Item* item, bool)
    {
        if (!item)
            return EQUIP_ERR_ITEM_NOT_FOUND;
        for (uint16_t slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_START + backpackSize; ++slot)
        {
            if (!backpack.count(uint8_t(slot)))
            {
                dest.assign(1, ItemPosCount(uint16_t((uint32_t(INVENTORY_SLOT_BAG_0) << 8) | slot), item->GetCount()));
                return EQUIP_ERR_OK;
            }
        }
        return EQUIP_ERR_INV_FULL;
    }

    bool StoreItem(ItemPosCountVec const& dest, Item* item, bool) { return StoreAt(dest, item) != nullptr; }

    void RemoveItem(uint8_t bag, uint8_t slot, bool)
    {
        if (bag == INVENTORY_SLOT_BAG_0)
        {
            backpack.erase(slot);
            return;
        }
        if (Bag* tab = GetBagByPos(bag))
        {
            if (slot < tab->contents.size())
                tab->contents[slot] = nullptr;
        }
    }

    void ItemRemovedQuestCheck(uint32_t, uint32_t) {}
    void ItemAddedQuestCheck(uint32_t, uint32_t) {}

private:
    Item* StoreAt(ItemPosCountVec const& dest, Item* item)
    {
        if (!item || dest.empty())
            return nullptr;
        uint16_t const pos = dest.front().pos;
        uint8_t const bag = uint8_t(pos >> 8);
        uint8_t const slot = uint8_t(pos & 255);
        if (bag == INVENTORY_SLOT_BAG_0)
        {
            backpack[slot] = item;
        }
        else if (Bag* tab = GetBagByPos(bag))
        {
            if (slot >= tab->contents.size())
                return nullptr;
            tab->contents[slot] = item;
        }
        else
        {
            return nullptr;
        }
        item->bagSlot = bag;
        item->slot = slot;
        return item;
    }
};
