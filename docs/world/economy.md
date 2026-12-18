---
id: world-economy
title: Economy & auction house
category: world
summary: How bots earn gold, sell loot, repair gear, and trade on the living auction house.
tags: [world, economy, auction-house, vendors, gold, repair]
relates_to:
  - world-living-world
  - server-settings-economy
  - server-admin-commands
---

# Economy & auction house

This page explains how bots generate gold, repair their equipment, sell surplus items to vendors, and take part in the auction house. The settings live in `aiplayerbot.conf` and `tortoisebots.conf`; see [Economy & auction house settings](../server/settings/economy.md).

## Economic philosophy

The Forever build gives a new pool bot a one-time starting purse: the pool creates plain level-1 characters with only the core's own starting items, and on its single spawn a bot rolls a start level, receives gold from the level-based [`AiPlayerbot.PoolStartingPurseCurve`](../server/settings/economy.md#aiplayerbotpoolstartingpursecurve) (default 0 g at level 1, 2 g at 10, 8 g at 20, 25 g at 30, 60 g at 40, 120 g at 50, 220 g at 60, interpolated, with a +/-50% spread from [`AiPlayerbot.PoolStartingPurseSpreadPercent`](../server/settings/economy.md#aiplayerbotpoolstartingpursespreadpercent)) and, at level 5 or above, one spawn kit ([`TortoiseBots.Pool.GearOnCreate`](../server/configuration.md#forevercore-module-keys-tortoisebotsconf), on by default). The purse is seeded only while the bot has no money, so re-logging, re-gearing, repairs or purchases never refill it; everything after the spawn is earned.

- **Looted and crafted goods:** items listed on the Auction House come from creature drops, quest rewards, gathering and bot crafting.
- **Drop rates:** [`AiPlayerbot.BotLootRateUncommon` / `BotLootRateRare`](../server/settings/economy.md#aiplayerbotbotlootrateuncommon--botlootraterare) can roll extra greens and blues on a masterless pool bot's own kills; both ship at `1.0`, which leaves the server's rates untouched.
- **Earned gold:** after the spawn purse, bots earn coin from quests, kills and vendor sales. Nothing else is granted.
- **Equipment:** the spawn kit is the only gear a bot is given. After it, a bot wears what it loots, crafts, buys or is given; the optional [`AiPlayerbot.PoolGearTopUpOnLevel`](../server/settings/economy.md#aiplayerbotpoolgeartopuponlevel) only fills empty or badly outdated slots at level-up. The autogear command can dress a bot on demand.
- **Food and tools:** [`TortoiseBots.AutoFood`](../server/configuration.md#forevercore-module-keys-tortoisebotsconf) keeps free and pool bots, hired companions and owned companion bots with a real-player master supplied with level-fitting food and water, and [`TortoiseBots.AutoTools`](../server/configuration.md#forevercore-module-keys-tortoisebotsconf) supplies the tool of each profession they know. Ammunition, reagents and crafting materials are bought, looted or crafted like any other item.

## Vendor liquidation & repairs

Bots manage their own money by balancing earnings against repairs, training and travel:

| Activity | Behavior | Control |
| :--- | :--- | :--- |
| **Vendor sales** | Bots sell grey junk and surplus gear in batches to avoid needless travel. | [`AiPlayerbot.VendorBatchMinCount`](../server/settings/economy.md#aiplayerbotvendorbatchmincount--vendorbatchminbagspace) |
| **Low-level vendor trips** | Bots below level 5 sell early items to nearby camp vendors. | [`AiPlayerbot.LowLevelVendorMaxDistance`](../server/settings/economy.md#aiplayerbotlowlevelvendormaxdistance) |
| **Spell money** | A bot short on gold for a trainable spell rank liquidates bags to fund training. | Automatic AI logic |
| **Equipment repairs** | Bots visit a repair vendor when overall durability drops below 30%, or any item below 10%. | Automatic AI logic |
| **Inventory cleanup** | When bags fill and no vendor is reachable, bots destroy low-value items in a fixed order. | Automatic AI logic |

<details>
<summary>Vendor trip batching & low-level sales in detail</summary>

- **Standard batching (level 5+):** a bot starts a vendor trip when its vendor-usable stock reaches [`AiPlayerbot.VendorBatchMinCount`](../server/settings/economy.md#aiplayerbotvendorbatchmincount--vendorbatchminbagspace) items and its bags are at least `VendorBatchMinBagSpace` percent full. A bot short on gold for its next trainable spell rank also heads to a vendor when its stock would cover the price, and bags at 80% or more also make it sell.
- **Beginner batching (levels 1-4):** the lower pair [`AiPlayerbot.LowLevelVendorBatchMinCount` / `LowLevelVendorBatchMinBagSpace`](../server/settings/economy.md#aiplayerbotlowlevelvendorbatchmincount--lowlevelvendorbatchminbagspace) lets new characters sell early pelts and broken weapons without waiting for full bags.
- **Camp distance:** masterless bots below level 5 only use vendors within [`AiPlayerbot.LowLevelVendorMaxDistance`](../server/settings/economy.md#aiplayerbotlowlevelvendormaxdistance).
- **Flip buys:** bots buy limited-supply stock to relist on the Auction House. Recipes and gear are bought once per item per visit; stackable stock is bought up to 10. Hunters and gun users buy ammo when they do not carry any.

</details>

<details>
<summary><a id="protected-inventory-items--cleanup-order-in-detail"></a>Protected inventory items & cleanup order in detail</summary>

- **Protected goods:** the usage classifier, not a sell filter, keeps rations the bot eats, bandages, potions, spell reagents and ammunition matching the equipped weapon out of vendor trash. Usable food, drink, potions and bandages are kept at any level.
- **Liquidated stock:** only grey trash, unneeded profession materials, and surplus equipment scoring lower than equipped gear are sold.
- **Destruction order:** when bags reach 90% and no vendor can be reached, bots destroy useless items first, then quest-class items only when coin is needed for a spell rank, then the cheapest grey trash, then materials and consumables last.

</details>

<details>
<summary>Mount savings & trainer reserves in detail</summary>

- **Trainer reserve:** bots keep back the money for upcoming class ranks. A trainer visit charges only ranks the bot can learn at its level.
- **Mount travel:** [`AiPlayerbot.MountBreakEvenFactor`](../server/settings/economy.md#aiplayerbotmountbreakevenfactor) keeps bots on foot for short trips: roughly 50 yards on a 60% mount and 30 yards on a 100% mount with the default `1.5` (`0` mounts for any trip).

</details>

## Living Auction House

Free bots sell their own loot on the Auction House and buy upgrades there with their own gold, so the house fills the way it would on a busy server. The living loop ships on (`TortoiseBots.World.Auction = 1` and `AiPlayerbot.AhMarketEnabled` / `AhMarketBuyer = 1`), needs online bots ([Managing & Resetting the Bot Pool](../server/bot-pool.md)), and either side can be turned off with its own switch. A standalone seller account also stocks the houses on its own, on by default (`AiPlayerbot.AhBot.Enabled = 1`), whether or not the organic market is on.

```mermaid
flowchart TD
    Loot["Bots loot mobs and craft goods"] --> Appraise["Own sell rules accept the item"]
    Appraise --> Lift["Lifted onto the auctioneer a trip is heading for, or walk to one (500 yd)"]
    Lift --> Post["Post natively"]
    Post --> Trade["Players and other bots browse, bid and buy out"]
    Trade --> Mail["Native mail settlement"]
```

- **Bot sellers:** [`AiPlayerbot.AhMarketEnabled`](../server/settings/economy.md#aiplayerbotahmarketenabled) runs the seller pass every [`AiPlayerbot.AhMarketInterval`](../server/settings/economy.md#aiplayerbotahmarketinterval) seconds. A free bot with sellable stock (including green/blue weapon or armour it will not wear) that is out of combat, ungrouped and on an open-world map posts at once if it already stands at a faction auctioneer. A bot already on an auction-house trip is lifted onto the auctioneer it is heading for, wherever that house stands on its map; a bot within 300 yards of a same-map faction auctioneer is lifted onto the nearest one. A bot farther out walks to a faction auctioneer within 500 yards. A lifted bot holds a trading lease (two seller passes plus a minute, kept between three and ten minutes) so the engine leaves it at the house until it posts. A free bot with loot to post, or with empty/white gear slots and at least 5 gold spare, also travels to its nearest faction auction house by the ordinary travel errand, with a per-bot 10-minute trip cooldown.
- **Bot buyers:** [`AiPlayerbot.AhMarketBuyer`](../server/settings/economy.md#aiplayerbotahmarketbuyer) lets a free bot that is already standing at a faction auctioneer scan the house (on a [`AiPlayerbot.AhMarketChanceBuy`](../server/settings/economy.md#aiplayerbotahmarketchancebuy) roll) and buy an affordable weapon or armour upgrade with its own gold. The buyer itself never walks, never teleports, equips a bought upgrade at once and skips its own listings.
- **Native mail settlement:** all bot auction transactions use the core's auction and mail systems. Gold owed to a player arrives in that player's mailbox.
- **Standalone seller:** [`AiPlayerbot.AhBot.Enabled`](../server/settings/economy.md#aiplayerbotahbotenabled) (on by default) stocks the neutral, alliance and horde houses from its own seller account, with no bot online. Listings appear and expire like any other; unsold ones are removed shortly before they expire. It adds at most three copies of one item and only one beside a player's or bot's listing, and keeps its price near the cheapest other listing, so it fills the house beside the bots' own postings instead of flooding it. It stays off while the core's own AuctionHouseBot is enabled, which the stock WoW Forever realm settings do; see [beside the core's AuctionHouseBot](../server/settings/economy.md#aiplayerbotahbotenabled). The Forever build ships this seller on with a target of a few hundred listings per house; TortoiseBots ships it off with 3000, a deliberate choice recorded in [ADR 0008](../adr/0008-living-auction-house-defaults.md).

<details>
<summary>Organic buyer mechanics in detail</summary>

- Only a free, idle, ungrouped, alive bot on an open-world map, already within interact range of a faction auctioneer, can buy. The trip to the house is the ordinary travel errand (empty/white gear slots with spare gold, or loot to sell), rate-limited per bot by a 10-minute trip cooldown.
- Each market pass selects up to `AiPlayerbot.AhMarketBatchSize` buyers; each rolls `AiPlayerbot.AhMarketChanceBuy` percent. A selected buyer scans one page of the house, rotating through pages.
- Candidates are weapons and armour the bot can equip now (effective required level and proficiency), uncommon quality or better, item level no higher than its level plus `AiPlayerbot.RandomGearMaxItemLevelAboveLevel`, not PvP or raid gear, and an upgrade for its class/role and slot (an empty slot, or clearly better than the worn piece); its own and its account's listings are skipped.
- The price ceiling is the highest of three times the item's unit value, four times the vendor buy price and ten times the vendor sell price. [`AiPlayerbot.AhMarketMaxSpendPercent`](../server/settings/economy.md#aiplayerbotahmarketmaxspendpercent) (default 25 % of current gold) and [`AiPlayerbot.AhMarketMaxSpendPerBot`](../server/settings/economy.md#aiplayerbotahmarketmaxspendperbot) bound a single purchase.
- Every item id on the page is examined against the cheap filters; the expensive upgrade probe stops at [`AiPlayerbot.AhMarketMaxOperations`](../server/settings/economy.md#aiplayerbotahmarketmaxoperations) probes, at [`AiPlayerbot.AhMarketBudgetUs`](../server/settings/economy.md#aiplayerbotahmarketbudgetus) microseconds, or after eight candidates on the page.
- A bought upgrade equips at once and logs `[W8] ah-market-buy bot=... item=... price=... slot=... old_ilvl=...->...`.

</details>

## Market administration

- **Watch it:** the server log prints one `[W8] ah-market` line per seller pass and one `[W8] ah-market-buy` line per buyer scan, with the bot and result. `.tb ahbot status` shows the standalone seller: the account and its characters, each house's listings against its target, the counters, and the offline buyer's `Buyer=`/`Bought=`/`Bids=`/`SkippedBid=`/`SkippedPrice=`/`Spent=`; `.tb ahbot reload|empty|update` reloads it, clears its listings or forces a cycle.
- **Keep the house honest:** [`AiPlayerbot.AhSellBlacklist`](../server/settings/economy.md#aiplayerbotahsellblacklist) names item ids bots never list; items any vendor sells without a stock limit are skipped automatically.
