---
id: server-settings-economy
title: Economy & auction house settings
category: server
summary: Configuration settings for the simulated auction house market, vendor trips, and bot economy.
tags: [config, economy, ah, auction-house, vendor]
relates_to:
  - world-economy
  - world-social
  - server-settings-world-population
---

# Economy & Auction House Settings

These settings configure the bot-run Auction House market, vendor selling thresholds, travel mount rules, and level-up gear and money upkeep. They go in `aiplayerbot.conf`; see [How configuration works](../configuration.md).

Administrative auction house commands are documented in [Admin commands](../admin-commands.md).

## Summary

| Setting | Default | What it does |
| :--- | :---: | :--- |
| [`AiPlayerbot.AhMarketEnabled`](#aiplayerbotahmarketenabled) | `1` | Lets free bots post their surplus on the Auction House. |
| [`AiPlayerbot.AhMarketInterval`](#aiplayerbotahmarketinterval) | `60` | Seconds between market passes. |
| [`AiPlayerbot.AhMarketBatchSize`](#aiplayerbotahmarketbatchsize) | `5` | Sellers and buyers handled per pass (1..5). |
| [`AiPlayerbot.AhMarketBuyer`](#aiplayerbotahmarketbuyer) | `1` | Free bots standing at an auctioneer buy upgrades with their own gold. |
| [`AiPlayerbot.AhMarketChanceBuy`](#aiplayerbotahmarketchancebuy) | `100` | Percentage chance per selected buyer that the scan runs. |
| [`AiPlayerbot.AhMarketBudgetUs`](#aiplayerbotahmarketbudgetus) | `2000` | Microsecond time budget for one buyer page scan. |
| [`AiPlayerbot.AhMarketMaxOperations`](#aiplayerbotahmarketmaxoperations) | `32` | Maximum item probes in one buyer page scan. |
| [`AiPlayerbot.AhMarketMaxSpendPerBot`](#aiplayerbotahmarketmaxspendperbot) | `0` | Maximum copper for one buyer purchase (0 = no cap). |
| [`AiPlayerbot.AhMarketBuyMaxItemLevelAboveLevel`](#aiplayerbotahmarketbuymaxitemlevelabovelevel) | `5` | Highest item level the AH market buyer takes: bot level + this. |
| [`AiPlayerbot.AhMarketMaxSpendPercent`](#aiplayerbotahmarketmaxspendpercent) | `25` | Maximum percentage of a bot's current gold for one purchase (1..100). |
| [`AiPlayerbot.AuctionPriceRefreshInterval`](#aiplayerbotauctionpricerefreshinterval) | `60` | Read but unused by the Forever build (see below). |
| [`AiPlayerbot.AhSellBlacklist`](#aiplayerbotahsellblacklist) | `18256` | Item ids bots never post to the Auction House. |
| [`AiPlayerbot.VendorBatchMinCount` / `VendorBatchMinBagSpace`](#aiplayerbotvendorbatchmincount--vendorbatchminbagspace) | `8` / `60` | Vendor-trip thresholds for level 5+ bots. |
| [`AiPlayerbot.LowLevelVendorBatchMinCount` / `LowLevelVendorBatchMinBagSpace`](#aiplayerbotlowlevelvendorbatchmincount--lowlevelvendorbatchminbagspace) | `3` / `25` | Vendor-trip thresholds for bots below level 5. |
| [`AiPlayerbot.LowLevelVendorMaxDistance`](#aiplayerbotlowlevelvendormaxdistance) | `600` | Maximum yard radius below level 5 bots travel to a vendor. |
| [`AiPlayerbot.MountBreakEvenFactor`](#aiplayerbotmountbreakevenfactor) | `1.5` | Safety factor on the distance before a bot mounts up. |
| [`AiPlayerbot.PoolGearTopUpOnLevel`](#aiplayerbotpoolgeartopuponlevel) | `0` | Opt-in: fill a pool bot's empty or outdated gear slots when it levels up. |
| [`AiPlayerbot.PoolStartingPurseCurve`](#aiplayerbotpoolstartingpursecurve) | `1:0,10:2,20:8,30:25,40:60,50:120,60:220` | Starting purse (gold) per level; points are interpolated. |
| [`AiPlayerbot.PoolStartingPurseSpreadPercent`](#aiplayerbotpoolstartingpursespreadpercent) | `50` | Random spread around the curve's expected value, plus or minus this percent. |
| [`AiPlayerbot.PoolMoneyTopUp`](#aiplayerbotpoolmoneytopup) | `0` | Opt-in: lift a broke pool bot to what its next class-trainer visit costs when it levels up. |
| [`AiPlayerbot.BotLootRateUncommon` / `BotLootRateRare`](#aiplayerbotbotlootrateuncommon--botlootraterare) | `1.0` / `1.0` | Extra green and blue drop rolls on a masterless pool bot's own kills. |
| [`AiPlayerbot.AhBot.Enabled`](#aiplayerbotahbotenabled) | `1` | The standalone offline auction-house seller stocks the houses on its own. |
| [`AiPlayerbot.AhBot.Buyer.Enabled`](#aiplayerbotahbotbuyerenabled) | `0` | The seller buys players' listings out at TB's fair price. |
| [`AiPlayerbot.AhBot.MinutesBetweenBuyCycle`](#aiplayerbotahbotminutesbetweenbuycycle) | `1` | Minutes between buyer scans (TB "a-b" range). |
| [`AiPlayerbot.AhBot.Buyer.IncludeBotListings`](#aiplayerbotahbotbuyerincludebotlistings) | `0` | Also buy pool bots' listings (off: players only). |

## Settings

### `AiPlayerbot.AhMarketEnabled`
Lets free bots post their surplus on the Auction House.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Also needs [`TortoiseBots.World.Auction = 1`](../configuration.md#forevercore-module-keys-tortoisebotsconf) (the shipped default). When both are on, a free bot whose bags hold sellable stock posts at once if it already stands at an auctioneer. A bot already on an auction-house trip is lifted onto the auctioneer it is heading for, wherever that house stands on its map; a bot within 300 yards of a same-map faction auctioneer is lifted onto the nearest one. Either posts on a later pass under a trading lease. A bot farther out walks to a faction auctioneer within 500 yards in its own zone and posts on arrival. Unusable green and blue weapons and armour are listed too, not only items whose usage value already says "auction". A free bot with loot to post or empty/white gear slots and spare gold also travels to its faction city auction house through the normal travel errand (same rule as the buyer leg). Listings go through the core's auction handlers, so deposits and throttles are the core's.

The bots must be online, which means the pool has characters and a target; see [Managing & Resetting the Bot Pool](../bot-pool.md) for `TortoiseBots.Pool.Enable` and `TortoiseBots.Pool.TargetOnline`. A failed attempt is retried no sooner than the next interval.

</details>

### `AiPlayerbot.AhMarketInterval`
Seconds between market passes.
**Default:** `60` · **Values:** seconds (5..3600) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The seller loop and the buyer pass run on this interval. At the defaults a pass runs once a minute, handling up to five sellers and five buyers: at 500 online bots that is 300 seller visits and 300 buyer page scans an hour, while each buyer scan is capped at 2 ms (`AhMarketBudgetUs`), so the whole pass stays under about 10 ms a minute (0.017 % of one core). A seller that is still walking keeps its own 45-second walk timeout. A lifted seller holds a trading lease for two intervals plus a minute, clamped between three and ten minutes, so it cannot be pulled off the house before the post.

</details>

### `AiPlayerbot.AhMarketBatchSize`
Sellers and buyers handled per market pass.
**Default:** `5` · **Values:** integers (1..5) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Caps how many eligible sellers and how many eligible buyers one pass considers. The rotation starts past the block it just handled, so the same bot is not always picked first. A visited seller posts every item its own sell rules accept; a visited buyer scans one page of the house.

</details>

### `AiPlayerbot.AhMarketBuyer`
Free bots standing at a faction auctioneer buy upgrades there with their own gold.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The buyer itself never walks or teleports: only a free, idle, ungrouped bot already within interact range of a faction auctioneer is considered. (The bot walks there through the ordinary auction-house travel errand when it has empty/white slots and spare gold, or loot to post.) It pages the house, examines every item of the page cheaply, and probes up to eight affordable uncommon-or-better weapons and armour pieces that fit the bot: usable now (effective required level and proficiency), item level no higher than the bot's level plus `AiPlayerbot.AhMarketBuyMaxItemLevelAboveLevel` (default 5: a green usually sits about five item levels above its required level), not PvP or raid gear, and an upgrade for its class/role and slot (an empty slot, or clearly better than the worn piece). It skips its own and its account's listings. The price ceiling is the highest of three times the item's unit value, four times the vendor buy price and ten times the vendor sell price; the bot's purse, `AiPlayerbot.AhMarketMaxSpendPercent` of its current gold and `AiPlayerbot.AhMarketMaxSpendPerBot` bound it. Purchases go through the native buyout, are equipped at once, and log `[W8] ah-market-buy bot=... item=... price=... slot=... old_ilvl=...->...`.

</details>

### `AiPlayerbot.AhMarketChanceBuy`
Percentage chance per selected buyer that its scan runs.
**Default:** `100` · **Values:** percentage (0..100; values above 100 are treated as 100) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

One roll per buyer considered in a pass when `AiPlayerbot.AhMarketBuyer` is on. `100` scans every selected buyer; `0` never buys. With the default interval and batch this is at most five page scans a minute.

</details>

### `AiPlayerbot.AhMarketBudgetUs`
Microsecond time budget for one buyer page scan.
**Default:** `2000` · **Values:** microseconds (100..20000) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The scan stops probing items when this budget is reached, so a pass cannot stretch the world tick.

</details>

### `AiPlayerbot.AhMarketMaxOperations`
Maximum item probes in one buyer page scan.
**Default:** `32` · **Values:** operations (1..256) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A hard ceiling even when time remains within `AhMarketBudgetUs`. The expensive item-usage probe also never runs on more than eight candidates per page; every item id on the page is still examined against the cheap filters.

</details>

### `AiPlayerbot.AhMarketMaxSpendPerBot`
Maximum copper amount for one buyer purchase.
**Default:** `0` · **Values:** copper amount (0 = no cap) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A candidate whose cheapest listing is above this price is skipped. It does not track cumulative spend.

</details>

### `AiPlayerbot.AhMarketBuyMaxItemLevelAboveLevel`

Default `5`. The highest item level the AH market buyer takes is the bot's level plus this value. It is separate from `AiPlayerbot.RandomGearMaxItemLevelAboveLevel` (the spawn gear's cap, `1`), because a green usually sits about five item levels above its required level: with `1` a bot would find almost nothing usable on the market.

### `AiPlayerbot.AhMarketMaxSpendPercent`
Maximum percentage of a bot's current gold one buyer purchase may cost.
**Default:** `25` · **Values:** percentage (1..100) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The buyer computes `current gold × percent / 100` when it evaluates an offer and skips any listing above it; the gold is read at purchase time. Together with the three-times-unit-value price ceiling and `AiPlayerbot.AhMarketMaxSpendPerBot`, it keeps a bot from spending its whole purse on one piece.

</details>

### `AiPlayerbot.AuctionPriceRefreshInterval`
Read into the settings object but no Forever build code uses it, so changing it does nothing.
**Default:** `60` · **Values:** seconds (5..3600) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The price-mirror refresh that reads this value lives in `runtime/PlayerbotRuntimeFacade.cpp`, which the Forever build does not compile.

</details>

### `AiPlayerbot.AhSellBlacklist`
Item ids bots never post to the Auction House.
**Default:** `18256` (Imbued Vial) · **Values:** comma-separated item ids · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Bots also never post items any vendor sells without a stock limit: any player can buy those at the vendor price, so no auction listing can be fair. Vendor-buy-to-flip uses the same rule.

</details>

### `AiPlayerbot.VendorBatchMinCount` / `VendorBatchMinBagSpace`
Vendor-trip thresholds for bots at level 5 or higher.
**Default:** `8` / `60` · **Values:** item count / bag-space percent · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A bot travels to a vendor once its vendor-usable stock reaches the item count and its bags are at least the given percent full. It also heads to a vendor early when selling would cover the gold for its next trainable class ability rank.

</details>

### `AiPlayerbot.LowLevelVendorBatchMinCount` / `LowLevelVendorBatchMinBagSpace`
Vendor-trip thresholds for bots below level 5.
**Default:** `3` / `25` · **Values:** item count / bag-space percent · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Beginner bots carry small starter bags, so the lower pair lets them sell their first loot and afford early spells.

</details>

### `AiPlayerbot.LowLevelVendorMaxDistance`
Maximum yard distance below level 5 bots may travel to a vendor.
**Default:** `600` · **Values:** yards (`0` disables the beginner radius) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

General travel below level 5 is restricted to keep fragile characters near their starting camp. This radius is the vendor exception: a vendor farther than this is not chosen.

</details>

### `AiPlayerbot.MountBreakEvenFactor`
Safety factor applied to the break-even distance before bots mount up.
**Default:** `1.5` · **Values:** float multiplier (`0` = mount for any trip) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A bot compares the remaining travel distance with the break-even distance for its best usable mount: run speed times cast time divided by the speed bonus, times this factor. With `1.5` that is roughly 350 yards on a 9% mount, 50 yards on a 60% mount and 30 yards on a 100% mount.

</details>

### `AiPlayerbot.PoolGearTopUpOnLevel`
Fills empty and clearly outdated equipment slots when a masterless pool bot reaches a new level.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

A pool bot at level 5 or higher gets its empty slots, and grey or white items six or more item levels below its level, filled from the gear generator the fresh seed uses. Green or better gear is never replaced; the shirt and tabard slots are left alone. The check runs once per level (after a restart, once at the current level) and only out of combat. Hired and guild-claimed bots are never touched.

</details>

### `AiPlayerbot.PoolStartingPurseCurve`
Sets the expected gold of a fresh pool bot's one-time starting purse for each level band.
**Default:** `1:0,10:2,20:8,30:25,40:60,50:120,60:220` · **Values:** comma-separated `level:gold` points (levels 1-60, gold may carry up to four decimal places) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

Points are in gold, linearly interpolated between the nearest two levels and clamped to the first and last points outside the listed levels. The default curve is 0 g at level 1, 2 g at 10, 8 g at 20, 25 g at 30, 60 g at 40, 120 g at 50 and 220 g at 60. A malformed or duplicate-level curve falls back to the default. The purse is seeded only while the bot's purse is empty, so a re-login, re-gear, repair or purchase never refills it; gold after the spawn is earned by play. `.tb pool purse fix [dry]` clamps existing pool bots to the upper bound of this curve for their level.

</details>

### `AiPlayerbot.PoolStartingPurseSpreadPercent`
Rolls the starting purse anywhere from minus to plus this percentage of the curve's expected value.
**Default:** `50` · **Values:** percent (`0`-`100`, clamped) · **Restart:** needed

<details>
<summary>How it works in detail</summary>

With the default `50`, a level-10 bot whose curve value is 2 g starts with 1 g to 3 g. At `0` every bot gets the curve's expected value. The same spread sets the upper bound used by `.tb pool purse fix`.

</details>

### `AiPlayerbot.PoolMoneyTopUp`
Tops up a broke masterless pool bot on level-up so it can afford its next class-trainer visit.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The fresh-bot seed leaves a pool bot with the level-based starting purse from `AiPlayerbot.PoolStartingPurseCurve`, and each class rank costs gold at a trainer. A bot that spends that seed early then stays broke and cannot buy its next rank. With this on, the level-up packet checks the bot once per level: the floor is what the next trainer visit needs with the trip gate's reserves kept aside first (repair, ammo, auction deposit, guild, then every trainable class rank), capped at **1 gold per bot level** (level 20 ⇒ at most 20 gold). The bot is given the difference up to that floor, never more, and nothing when its purse already covers it. A bot that skipped several trainer visits is lifted only to the per-level cap, not the whole backlog; a restart gives every bot one check at its current level.

Only a masterless pool bot is touched. Hired companions, guild-claimed bots and any bot with a live player master keep the purse their player manages, and gold-cheat bots are skipped because they never run short. The last level handled is kept in memory, not in the database.

</details>

### `AiPlayerbot.BotLootRateUncommon` / `BotLootRateRare`
Multipliers on a masterless pool bot's own green (uncommon) and blue (rare) drop chances.
**Default:** `1.0` / `1.0` · **Values:** float, `1.0` or below = the server's rates, above `1.0` adds `(value - 1)` times the server's chance · **Restart:** needed

<details>
<summary>How it works in detail</summary>

The extra roll runs on the host loot path when a pool bot's own kill awards experience, after the core has rolled the corpse and before the loot window can be opened. Only a masterless pool bot's personal loot is touched: a real player's kill, a hired companion, an owned alt and a pool bot that has a player master keep the server rates, and a corpse the core rolled for a group is never changed.

For each quality, the bot rolls the creature's own loot table `value - 1` more times and keeps only that quality's items, so with `2.0` a pool bot's expected green or blue drops are about twice the ordinary chance. The roll uses the core's own table, conditions and reference expansion, so it stacks on `Rate.Drop.Item.Uncommon` / `Rate.Drop.Item.Rare`: the setting means the same thing whatever those server rates are. Quest-only drops, quest starters, quest-class items and an item the bot already holds at its unique limit are skipped. Up to ten whole extra rolls per quality are applied; a fractional part is one roll whose items are kept at that probability. The shipped `1.0` / `1.0` leaves every drop at the server rate.

</details>

### `AiPlayerbot.AhBot.Enabled`
The offline auction-house seller stocks the neutral, alliance and horde houses on its own.
**Default:** `1` on ForeverCore (the Turtle build keeps `0`) · **Values:** `0` off, `1` on · **Restart:** no (`.tb ahbot reload`)

<details>
<summary>How it works in detail</summary>

A dedicated seller account (`AiPlayerbot.AhBot.AccountName`, default `TBAHBOT`) is created on the first run with a random password that is never stored or logged; `AiPlayerbot.AhBot.SellersPerFaction` characters per faction are created on it. They never log in: they exist so a listing shows a seller name and the core has a mailbox for a sale. The characters are recorded in `tortoise_bots_ahbot_seller` (`forever/sql/characters/2026_11_26_00_tb_ahbot_seller.sql`, applied like the other module tables; without it the seller still works from the account's own character rows, but the dashboard cannot list the sellers).

Every `AiPlayerbot.AhBot.MinutesBetweenSellCycle` it tops each house up to `AiPlayerbot.AhBot.<Alliance|Horde|Neutral>.MinItems` (300 per house on ForeverCore, because an average client browses a few hundred listings; the Turtle build keeps 3000) and at most `AiPlayerbot.AhBot.<Faction>.MaxItems`, with at most `.ItemsPerCycle` new listings per cycle, choosing items and prices with TB's rules: `ListedItemLevel*`, `EquipLevel*`, `ListProportions`, `PriceMultiplier.*`, `PriceMinimumCenterBase.*`, `ListingExpireTimeInSecondsMin/Max` and the rest of the `AiPlayerbot.AhBot.*` keys in [config-keys.md](../../server/config-keys.md). Unsold listings are removed about a minute before they expire, so the seller mailbox only receives sale notices, which it purges; a listing a player or bot buys lands in that buyer's mailbox as usual.

Keeping the seller on by default with a few hundred listings per house is a deliberate ForeverCore choice, not a port gap: TortoiseBots ships it off with 3000 per house. The living bot market now ships on as well, so a fresh server fills its houses from both sides; turn the seller off with `AiPlayerbot.AhBot.Enabled = 0` and the organic market off with `TortoiseBots.World.Auction = 0`. See [ADR 0008](../../adr/0008-living-auction-house-defaults.md).

The organic bot market (`AiPlayerbot.AhMarketEnabled`) keeps running beside it. The seller adds at most three copies of one item per house, and only one when another listing of that item already stands there; its unit price is capped at five times the cheapest foreign unit price and never goes below the item's vendor sell price, so it fills gaps instead of flooding a page. The neutral (1), alliance (2) and horde (6) houses are stocked, the same houses the core's own AHBot fills; with `AllowTwoSide.Interaction.Auction = 1` only the neutral house is used. The goblin houses (7) are not stocked.

**Beside the core's own AuctionHouseBot.** ForeverCore has its own auction-house bot in the core (`AuctionHouseBot.*` keys), with its own seller and buyer. The WoW Forever realm settings that ship with every release (`worldserver.conf.d/zz-1-wow-forever-realm.conf`) turn it on. The two never run together: while `AuctionHouseBot.Seller.Enabled` or `AuctionHouseBot.Buyer.Enabled` is on, this whole service (the seller, the buyer below and its bids) logs one error and does nothing, and `.tb ahbot status` shows `core-ahbot=on`. So on a stock WoW Forever server the core's bot fills and buys at the houses, and this service is idle. The bots' own market ([`AiPlayerbot.AhMarketEnabled`](#aiplayerbotahmarketenabled), [`AiPlayerbot.AhMarketBuyer`](#aiplayerbotahmarketbuyer)) is not affected and keeps running beside either one.

To use this service instead, set `AuctionHouseBot.Seller.Enabled = 0` and `AuctionHouseBot.Buyer.Enabled = 0` in `worldserver.conf.d/zz-9-local.conf` (read last and never replaced by an update; do not edit the zz-1 file) and restart the world server. The two buyers pick listings differently: the core's buyer skips an item listing nobody has bid on yet (it joins only after a player bid), while this service, with [`Buyer.BidAgainstPlayers`](#aiplayerbotahbotbuyerbidagainstplayers) on, may place the first bid itself.

`.tb ahbot status|reload|empty|update` reads, reloads, empties or forces it. The status line ends with the buyer's cycle: `buy-cycle=[... houseN:ids=,examined=,candidates= passed-over: <rule>=<count> ...]`, how many listings the scan has passed over and the first rule each one failed (`owner-unknown` for the core AuctionHouseBot's own listings, `pool-owner`, `too-young`, `owner-online`, `seller`, `expired`), so a buyer that never bids shows why.

The buyer below (`AiPlayerbot.AhBot.Buyer.Enabled`) is part of the same service and uses the same seller characters.

</details>

### `AiPlayerbot.AhBot.Buyer.Enabled`
The seller's characters buy players' auction listings out at TB's fair price, or bid on them when bidding is on.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** no (`.tb ahbot reload`)

<details>
<summary>How it works in detail</summary>

Every [`AiPlayerbot.AhBot.MinutesBetweenBuyCycle`](#aiplayerbotahbotminutesbetweenbuycycle) each house is scanned for listings it may take, and up to [`Buyer.BuyCandidatesPerBuyCycle`](#aiplayerbotahbotbuyerbuycandidatesperbuycycle) of them are looked at under the same per-tick op cap and time budget as the seller (`.tb ahbot status` shows `Bought=`, `Bids=`, `SkippedBid=`, `SkippedPrice=` and `Spent=`). The scan is a step of that budget, not a pass over the house: it checks the tick budget before every unit of work and resumes where it stopped on the next tick, so a large house cannot hold the world thread. A house's id index is rebuilt the same way, a chunk of ids per tick, and resumes from the last id it copied instead of copying the whole house at once. It stops on the first listing it did not examine, so a listing after an overpriced one is reached by the next cycle, and each sweep starts at a different position, so the listings after the start are reached first.

A listing qualifies when a player owns it, it is older than [`Buyer.MinListingAgeSeconds`](#aiplayerbotahbotbuyerminlistingageseconds), it has a buyout (or, with [`Buyer.BidAgainstPlayers`](#aiplayerbotahbotbuyerbidagainstplayers) on, a minimum bid alone is enough), it is still running, and no seller character owns or bid on it. The owner's account has to be verified as a player (or as a pool account when [`Buyer.IncludeBotListings`](#aiplayerbotahbotbuyerincludebotlistings) is on); an owner whose account cannot be looked up is skipped, so extra gold cannot circulate back into the pool. The current bidder must be offline: the refund of an outbid bid is handed to an online player's mailbox the moment it is written, before the database has the sale, so his listing waits until he logs off. A buyout also waits for the poster, whose sold mail is written the same way; a bid writes the poster nothing, so a poster who is still online may be bid on and is notified at once (the core's own owner-bid message). One owner classification is made per account per scan, a few a tick at most, and an account whose lookup failed is not asked again for a minute.

The price is TB's fair value for the item, [`Buyer.AcceptablePriceModifier`](#aiplayerbotahbotbuyeracceptablepricemodifier) applied; a posting whose whole price is above it is left alone. A commodity's whole price is its unit price times every item in the posting. With [`Buyer.PreventOverpayingForVendorItems`](#aiplayerbotahbotbuyerpreventoverpayingforvendoritems) on (the default), an item any vendor stocks is never bought above what a vendor pays for the whole posting (the item's sell price times every item in it); trade goods are exempt because their vendor price is meaningless as a market value.

**Buying out or bidding:** when the rule answers buyout, the buyer takes the listing as the core's own auction-house bot does. When it answers bid and [`Buyer.BidAgainstPlayers`](#aiplayerbotahbotbuyerbidagainstplayers) is on, the buyer outbids the player: the outbid bidder is mailed his money back, the seller character becomes the bidder at the calculated amount (the listing's minimum bid, the next increment, or the whole fair value with [`Buyer.AlwaysBidMaxCalculatedPrice`](#aiplayerbotahbotbuyeralwaysbidmaxcalculatedprice)), the owner is notified at once when online and the bid is visible to everyone browsing the house. When the switch is off (the default), a bid verdict is counted in `SkippedBid=` and the listing is left untouched, so no player is outbid by the seller; `SkippedBid=` therefore counts only listings the configuration excludes, never ones the price refused.

A buyout follows the core's own auction-house bot: the previous bidder (if any) is mailed his money back, the poster gets the sold mail with the gold minus the house cut, and the auction delete is the transaction's last statement. A bid writes the outbid bidder's refund and the auctionhouse row (with the bidder-history row) in one transaction. Before any money moves, either settlement is written to a small journal in the characters database (the module creates it, like the seller registry) whose kind column says buyout or bid; while that table cannot be read the buyer takes no listing at all.

A lost database connection makes the core retry one statement on a new connection, which can commit a single statement of a transaction on its own, so a payout mail can land while the rest of the transaction rolls back. The journal makes that recoverable. A buyout reads back the auction row and both payout mails, and the listing is counted as bought only when the row is gone and both mails are there; a row still there is put back unchanged only when neither mail exists, because then nobody was paid, and once a mail landed the sale is finished instead - the row is deleted and the missing mail sent - because undoing it would pay the same sale twice. A bid reads back the auctionhouse row's bidder and amount and the outbid bidder's refund mail: the bid is counted only when the row names the seller character and the refund is there; a row still on the previous bidder with no refund mail is put back untouched, and once the refund landed the row is written to match it instead - never a second refund to the same bidder. A missing mail is sent again (it carries the auction id in its subject, so it can never be confused with another sale) and checked on the next tick. Both payout mails are written with the configured mail delivery delay, so a player cannot claim one before the buyer has read the proof and sent the other. The bought item leaves the world through the core's item deletion only once the sale is confirmed, and a restart finishes the journal rows a previous run left behind before any new buyout, a window of rows per pass and resuming where the last pass stopped; a payout whose character was deleted can never be mailed, so that sale is finished without it and the log says so. The gold paid is conjured, exactly as the core's own buyer does it; it is not taken from any character's purse. If a read cannot answer, the buyer starts no new buyout, logs why, holds the settlement and retries every 30 s until the database answers; a settlement is never given up. The checks, the repaired mails and the item cleanup run inside the same per-tick time budget as the scan (at most four checks a tick), so a slow characters database cannot hold the world thread past it.

`.tb ahbot reload` re-reads the keys; `Buyer.Enabled = 0` stops new purchases and bids and leaves the queue empty.

</details>

### `AiPlayerbot.AhBot.MinutesBetweenBuyCycle`
Minutes between buyer scans.
**Default:** `1` · **Values:** `1` or a TB `"a-b"` range in minutes (1..1440) · **Restart:** no (`.tb ahbot reload`)

### `AiPlayerbot.AhBot.Buyer.BuyCandidatesPerBuyCycle`
How many listings one buyer cycle looks at.
**Default:** `1` · **Values:** `1` or a TB `"a-b"` range, clamped 1..1000 · **Restart:** no

### `AiPlayerbot.AhBot.Buyer.MinListingAgeSeconds`
How old a listing must be before the buyer may take it.
**Default:** `300` · **Values:** seconds, clamped 0..86400 · **Restart:** no

### `AiPlayerbot.AhBot.Buyer.IncludeBotListings`
Also buy the free pool bots' listings, TB parity.
**Default:** `0` · **Values:** `0` players only, `1` pool bots too · **Restart:** no

### `AiPlayerbot.AhBot.Buyer.PreventOverpayingForVendorItems`
Never buy a vendored item above its vendor sell price.
**Default:** `1` · **Values:** `0` off, `1` on · **Restart:** no

### `AiPlayerbot.AhBot.Buyer.BidAgainstPlayers`
Let the offline buyer outbid players instead of only buying listings out.
**Default:** `0` · **Values:** `0` off, `1` on · **Restart:** no (`.tb ahbot reload`)

With it on, a listing the fair-value rule answers bid on gets a bid from a seller character: the previous bidder is mailed his money back and the seller character becomes the bidder. With it off, such a listing is counted in `SkippedBid=` and left alone. Both this and the buyer are off by default, so a fresh server never outbids a player.

### `AiPlayerbot.AhBot.Buyer.AlwaysBidMaxCalculatedPrice`
Bid the whole fair value instead of the listing's minimum bid or next increment.
**Default:** `0` · **Values:** `0` the minimum/next increment, `1` the fair value · **Restart:** no (`.tb ahbot reload`)

Only affects a bid, so it needs `Buyer.BidAgainstPlayers` on. The amount never exceeds the fair value or the vendor guard above.

### `AiPlayerbot.AhBot.Buyer.AcceptablePriceModifier`
Multiplier on the buyer's fair value.
**Default:** `1.0` · **Values:** float, `0` = buy nothing · **Restart:** no (`.tb ahbot reload`)

## Features and keys the Forever build does not use

### Unused economy keys

`AiPlayerbot.AhMarketBuyValue` and `AiPlayerbot.AhMarketVariance` are read into the settings object and appear in the shipped template, but no code the Forever build compiles uses them: the organic buyer prices with the fixed three-times-unit-value ceiling above. Setting either changes nothing.

Legacy synthetic-supply keys (`AiPlayerbot.AhMarketSyntheticSupply`, `AhMarketChanceSell`, `AhMarketMaxQuality`, `AhMarketMaxLevel`, `AhMarketDynamicLevel`, `AhMarketLevelRefresh`, `AhMarketBidMin`, `AhMarketBidMax`, `AhMarketTimeMin`, `AhMarketTimeMax`) are not read by any build here; the config reader ignores unknown keys, so old lines load cleanly and do nothing.
