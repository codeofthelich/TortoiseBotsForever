---
id: server-settings-guild-orders
title: Guild order settings
category: server
summary: Configuration switches for guild bank access and the bot rank that guild orders use.
tags: [config, guild, orders, guild-bank, rank]
relates_to:
  - play-guild-orders
  - server-settings-economy
---

# Guild Order Settings

Guild orders use the guild bank and one shared bot rank. The rank switch lives in `tortoisebots.conf`; see [How configuration works](../configuration.md). Bank tab permissions still apply.

## Summary

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`TortoiseBots.World.GuildOrderBotRank`](#tortoisebotsworldguildorderbotrank) | `1` | Gives every bot in a guild with a real player one shared rank. |
| [`AiPlayerbot.CraftToolsAlways`](#aiplayerbotcrafttoolsalways) | `1` | Keeps the tools crafting recipes need in the bot's bags. |
| [`AiPlayerbot.GuildOrderBankWithdraw`](#aiplayerbotguildorderbankwithdraw) | `1` | Lets a craft order take a missing reagent out of the guild bank. |
| [`AiPlayerbot.GuildOrderBankGold`](#aiplayerbotguildorderbankgold) | `1` | Lets a capped order spend guild gold on auction purchases before its own gold. |
| [`AiPlayerbot.GuildOrderPlayerBuy`](#aiplayerbotguildorderplayerbuy) | `0` | Lets a player give a Buy order from the addon. Off, the addon refuses one with `buy-disabled`. |
| [`AiPlayerbot.GuildOrderPlayerFarm`](#aiplayerbotguildorderplayerfarm) | `1` | Which Farm orders a player may give: `0` none, `1` herbs and ore only, `2` everything. A refused Farm order gets `farm-disabled`. |
| [`AiPlayerbot.GuildOrderSubOrders`](#aiplayerbotguildordersuborders) | `1` | Lets a craft order ask another free guild bot for a reagent it cannot source. |
| [`AiPlayerbot.GuildOrderSubOrderDepth`](#aiplayerbotguildordersuborderdepth) | `3` | Deepest sub-order chain (the top order counts as 1). |

## Settings

### `TortoiseBots.World.GuildOrderBotRank`
Whether bots in a guild with a real player share one rank for guild bank access.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** no, read on demand (`.reload config` applies it)

When on, a bot joining such a guild takes the guild's bot rank (the lowest by default), so all bots share one rank the master can open bank tabs to. A rank you give a bot by hand stays. Guilds made only of bots keep their own ranks. With the switch off the server applies no ranks and the access report shows no rank.

The bot rank is also granted view, deposit and withdrawal on every bought bank tab. A guild whose master is a bot buys tab 1 itself (100 g from the guild bank, the master deposits the shortfall); a player-owned guild never has a tab bought for it. The grant uses the core's own guild-rank path, so it applies without a restart once the guild master is online, and it is stored for the next start.

### `AiPlayerbot.CraftToolsAlways`
Keeps the tools a crafting recipe needs in the bot's bags.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

When on, a bot never treats a profession tool as spare loot: the tools a crafting spell needs stay in its bags, so it never sells or auctions one. Off, a tool is treated like any other item the bot does not need. [`TortoiseBots.AutoTools`](../configuration.md#forevercore-module-keys-tortoisebotsconf) grants tools a bot is missing; this key keeps the ones it has.

### `AiPlayerbot.GuildOrderBankWithdraw`
Whether a craft order may take a missing reagent out of the guild bank.

**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** no

On, a craft order checks the guild bank for a missing reagent before it crafts, buys or gathers it. A banker within 300 yards is walked to and used at once; otherwise the bot walks to a guild banker on its own continent, the same walk a finished delivery uses, so a reagent banked by a sub-order in the field is not stranded. The withdrawal uses the bot rank's tab rights and its daily withdrawal allowance, so a tab it cannot open or an allowance already spent refuses the withdraw. A refusal keeps the bank off that order for ten minutes and the order works the other sources in the meantime. The bank count is read from the characters database at most once per guild every 30 seconds, never per bot tick.

Off, the guild bank is not read for reagents: a craft order crafts, buys and gathers only. A sub-order's interim reagent then goes bot to bot instead of through the bank, since the parent could not take a banked reagent back out: a trade when the crafting bot is within reach, otherwise mail. Bank delivery of a top-level order's finished items is not affected, and neither is `AiPlayerbot.GuildOrderBankGold`, which funds auction purchases.

See [guild orders](../../play/guild-orders.md#where-the-bot-gets-items) and [guild bank access](../../play/guild-orders.md#guild-bank-access).

### `AiPlayerbot.GuildOrderPlayerBuy`
Whether a player may give a Buy order from the addon.

**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** no, read on demand (`.reload config` applies it)

On, a player's Buy order goes through the same preview and order store as a farm or craft order: the bot checks its bags and mailbox, then buys the item at the auction house (guild gold first within the order's `gold=` cap, then its own gold). A Buy order never farms the item, so a listing it cannot find or afford ends the order. The addon advertises the `guild-orders` capability without `guild-order-nobuy`, so its Buy option stays visible, and the give is accepted.

Off, the addon and the chat command refuse a Buy order with `buy-disabled` and the addon hides the option. Farm and craft orders still buy missing materials on the auction house themselves; this key only gates a Buy order a player gives directly.

See [Buy orders](../../play/guild-orders.md#buy-orders).

### `AiPlayerbot.GuildOrderPlayerFarm`
Which Farm orders a player may give from the addon.

**Default:** `1` · **Values:** `0` none, `1` herbs and ore only, `2` everything · **Restart:** no, read on demand (`.reload config` applies it)

Bots farm herbs and ore reliably; farming creature drops and skins (cloth, leather) is still being reworked, so the default takes only items a herb or ore node gives. A Farm search lists only the items the mode takes, and a Farm give or preview for any other item is refused with `farm-disabled` and a plain reason. At `0` the server does not advertise `guild-order-farm`, so the addon hides its Farm option and opens on Craft. At `2` every farmable item is offered as before. Craft orders that need a material can still send a helper to farm it; this key only gates a Farm order a player gives directly.


### `AiPlayerbot.GuildOrderBankGold`
Whether an order may draw guild gold from the guild bank to pay for auction purchases.

**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** no

On, an auction purchase spends guild gold first, up to the order's `gold=<copper>` cap, and the bot's own gold only for the rest (still within that cap). Only an order that carries a `gold=<copper>` cap draws bank gold: without one it pays with the bot's own gold only. The record of the right is not enough on its own, either: the giver's rank right is checked again at every banker visit, so a demoted giver or one who left the guild stops the draw. The bot draws the gold at a guild banker within 80 yards of the auctioneer, one visit per purchase, and pays back whatever it did not spend on its next banker visit. Only an order whose giver held the guild's withdraw-gold rank right when the order was created may draw bank gold: giving an order needs the officer-notes right, which is not the same permission. Orders given before that right was recorded, or from the console, use the bot's own gold. The core's own rules still apply: the bot rank must have the withdraw-gold right and stay inside its daily withdrawal limit; when the bank has nothing, the rank may not withdraw or the banker cannot be reached, the bot gives the bank visit up after three trips (so it never shuttles between banker and auctioneer), the purchase uses the bot's own gold, and the order reports the bank refusal (`bankdenied`) until the leg moves on. Off, orders spend only the bot's own gold.

Auction purchases also refuse a listing priced far above the item's reference: three times the auction houses' own unit value for the item, else four times its vendor buy price, else ten times its vendor sell price, else 10 silver. An order without `gold=<copper>` therefore has no spending cap and never draws guild gold, but it still never pays an absurd listing with the bot's own gold.

Without `gold=<copper>` an order has no spending cap; `gold=0` lets an order spend nothing at all. See [guild orders](../../play/guild-orders.md#where-the-bot-gets-items).

### `AiPlayerbot.GuildOrderSubOrders`
Whether a craft order may ask another guild bot for a reagent it cannot source.

**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** no

On, a craft order that has no source for a missing reagent queues a child order for a free guild bot that knows the recipe or can reach the item. The child hands the reagent over by the fastest path: a trade window when the crafting bot is close, a mailbox sooner than the guild bank, otherwise the guild bank (the crafting bot walks to a banker and withdraws it). The parent keeps working its other components while it waits. The full rules are on [guild orders](../../play/guild-orders.md#sub-orders).

Off, a missing reagent with no source leaves the order as it does with no sub-orders: the item stays unsupplied and the parent keeps retrying its own sources. Nothing is ever asked of another bot.

### `AiPlayerbot.GuildOrderSubOrderDepth`
How deep a chain of sub-orders may go.

**Default:** `3` · **Values:** `1`-`16` · **Restart:** no

The top-level order counts as 1, so the default allows the top order plus two levels of children. A request that would pass the limit goes to the parent's need list instead of creating a child. Values outside `1`-`16` fall back to `3`.

### `AiPlayerbot.GuildOrderAuctionVisits`
**Not on ForeverCore yet.** The Forever auction leg makes one listing search at the nearest faction auctioneer within 300 yards, then hands off; a reagent's leg is entered at most twice per order round, fixed in the host policy. This key still drives the legacy travel path only, so setting it does not change a Forever order.
