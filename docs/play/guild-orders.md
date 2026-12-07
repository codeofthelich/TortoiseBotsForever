---
id: play-guild-orders
title: Guild Orders
category: play
summary: How to send guild bots to farm or craft items for the guild bank, and what each order state means.
tags: [guild, orders, farm, craft, guild-bank]
relates_to:
  - play-commands-roster-and-hiring
  - play-commands-addon
  - play-getting-started
  - server-settings-guild-orders
---

# Guild Orders

In your own guild you can send a bot to fetch items for real: it crafts or gathers them and brings them to the guild bank. No cheats: the bot gathers, crafts and shops the same way a player would. Orders are given and followed in the **TortoiseBotsForeverManager** addon (the Guild tab), not from chat.

## Quick start

Before you start:

- A bot of yours in the guild. Invite a pool bot like any player (`/ginvite <name>`); it accepts when it may (see [Guild bots](getting-started.md#guild-bots)).
- Your guild rank must be allowed to edit officer notes.
- For bank delivery, an unlocked guild bank. A guild whose master is a bot opens tab 1 itself; in a player-owned guild the bots' rank is opened on every tab you unlock. Without an unlocked bank, finished items go by mail. See [Guild bank access](#guild-bank-access).

Example: 20 Copper Ore from a bot:

1. Open the addon (`/tbfm`, or `/tb`), go to the **Guild** tab and press **Order** next to the bot. Search for "copper ore", pick the Farm order and set the amount to 20.
2. Press Send. The bot checks its own bags, then works the order.
3. When the 20 are together, it travels to the nearest guild banker or mailbox on its own continent and hands them in. If the bank refuses, it mails them to you; a bot that cannot reach any banker or mailbox mails them from where it stands.
4. The order list shows the delivered count while it runs, and the row ends `done` or `mailed`.

While a bot works an order it is not taken offline at the end of its usual session: it keeps playing until the order finishes, or until its `hours` limit or the order's own timeout ends it. A server restart, `.tb pool stop` or an empty realm can still log it out; the order keeps its progress and resumes when the bot is back online.

## Order types

| Order | What the bot does |
| :--- | :--- |
| Farm | Only farms: it takes the item from its bags or mailbox, then gathers a herb or ore node it can see, or fishes. A leather item is skinned from the animals of a planned zone: the bot needs the Skinning skill high enough for their level and a skinning knife, and it hunts, skins and loots them there. It skins only an animal whose corpse can give the ordered leather, so a Thick Leather order does not fill its bags with Heavy Leather taken from whatever else it killed. A trade good such as cloth, meat or a spider part is dropped by the creatures of a planned zone: the bot hunts those creatures on purpose and loots them, and needs no profession for it; the creatures must be within two levels above the bot. Hostile and neutral animals both count (a boar never attacks first, but the order may still send the bot after it); a creature friendly to the bot is never hunted. It never crafts, never buys at a shop or the auction house and never asks another bot. When no node of the item is in reach, it travels to a planned zone for it on its own continent and works the spawns there, flying when the zone is far. It stays with that zone until it arrives, then a zone that runs dry, is outgrown, sees three deaths there or gives no new item for an hour moves the order to the next zone of its plan. A zone across the sea, or a far island the travel layer cannot fly to, is not chosen while a zone it can reach exists; a leg that cannot reach any planned zone ends `cant` with reason `noprogress` instead of walking in place. An item every shop sells without a stock limit is refused up front with `nosource`. |
| Craft | Crafts the item if it knows the recipe. It collects missing reagents from its bags and mailbox, takes a missing reagent from the guild bank when a banker is in reach (see [Guild bank access](#guild-bank-access)), crafts a missing intermediate, buys a missing reagent on the auction house, and only then gathers a reagent node in reach. It stands still for each cast and stays put until the batch is finished, then carries on. While it waits on a reagent or a delivery it starts no new fights, so its next step runs as soon as the fight it is in ends. A reagent with no source it can reach is requested from another guild bot (see [Sub-orders](#sub-orders)). With no recipe, it buys the item, then gathers or fishes for it. |
| Buy | Checks its bags and mailbox, then buys the item at the auction house (guild gold first within the order's `gold=` cap, then its own gold). It never farms the item, so a listing it cannot find or afford ends the order. The server must allow player Buy orders: see [Buy orders](#buy-orders). |
| Enchant | One permanent enchant on your own item from a bot that knows it. The bot uses the reagents already in its bags and waits for you to bring the rest; it meets you in its capital and enchants the item in a trade. See [Enchant orders](#enchant-orders). |

The addon preview checks the order before it is created: an item the bot cannot source, or a craft it cannot make, is refused there. A farm order is checked against the same plan the bot will run, so an item with no zone it can farm on its own continent is refused `nosource` at the give instead of being accepted and ending a minute later, and the plan's zone is named in the order row from its first tick. A Buy order is only offered when the server's Buy switch is on; an enchant order lists the enchant spells the bot knows.

**Time estimate.** A farm order's preview also says how long it expects to take. The estimate adds the plan's travel to the zone, the plan's work (herb, ore and fish spots use their items-per-minute score; drops and skins use the source's chance at five actions a minute), and ten minutes to deliver to the bank or mailbox. The give answer carries the same estimate in its acknowledgement, for example `estimate ~70 min: travel 55 + work 5 + delivery 10 min; zone Desolace`. When the plan cannot price travel or work, the answer says `at least` and names the unknown part, so the total reads as a minimum rather than a promise. Craft, Buy and Enchant orders do not carry this estimate.

Farm-zone travel works for a bot while the order runs: it walks to the planned zone itself, grouped with a player or not, and follows its master again when the order hands off. The route keeps clear of the other faction's guarded towns: an order trip lands at a flight point whose remaining walk avoids one, as long as that landing is not far past the nearest known flight point, and it never farms a spot inside one. An order trip also never walks ground rated above the bot's own level: when the walk would cross it, the bot boards a flight from the nearest master of its faction, and a zone it can neither fly to nor walk to safely counts as unreachable, so the plan moves on. A fight on the way or a death does not cancel the trip: the bot keeps walking (or flies) to the order's destination between fights. While the order runs, its leg owns the bot: it starts no fight of its own, so a camp beside the road is walked past instead of ground out, and only a creature that attacks it is answered. A bot bound to a player that may not leave on its own (told to `stay` or `guard`, or still wandering instead of following) refuses the order up front with `grouped`; release it and give the order again.

**While an order runs, its stock stays with it.** The bot keeps everything the order needs or produces out of the junk sale, the auction house, a disenchant, an explicit destroy and its own personal bank deposit: the ordered item, its reagents (including the `need` list and the materials you said you would bring), whatever a sub-order supplies, and crafted intermediates. The stock stays in its bags until the delivery to the guild bank or your mailbox, so a reagent you just traded for cannot disappear from the order.

**Order options.** Three extra switches change how the bot works an order:

- **Working time (`hours`):** whole hours 1–24, or `inf` for no limit (the default). Only time the bot actually works counts. When the limit runs out it brings what it already holds to the guild bank (or mails it) and the order ends `cant` with reason `timeout`; whatever it did not finish stays unfinished.
- **Keep in stock (`keep`):** after the ordered amount lands in the guild bank the order does not end. It watches the bank and starts another round when the stock drops below the ordered amount. The watch lasts until you cancel the order.
- **Materials you bring (`bring=`):** craft orders only. Tick the base materials you will supply yourself: the bot never buys, gathers, crafts or asks another bot for those, it counts only what sits in its bags, its mailbox and the guild bank, and the part still missing appears in the order's `need` list.

## Buy orders

Farm orders take herbs and ore for now: bots finish those reliably, while farming creature drops and skins (cloth, leather) is still being reworked. A Farm search lists only herb and ore items, and a Farm order for anything else is refused with a short reason. A server owner can change this with [`AiPlayerbot.GuildOrderPlayerFarm`](../server/settings/guild-orders.md#aiplayerbotguildorderplayerfarm) (`0` no Farm orders, `2` everything).

A Buy order buys the item on the auction house instead of farming or crafting it. It is off by default because the guild pays real gold: a server owner turns it on with [`AiPlayerbot.GuildOrderPlayerBuy`](../server/settings/guild-orders.md#aiplayerbotguildorderplayerbuy) and a config reload (or restart).

- With the switch on, the addon offers **Buy** in the order window and lets the give through. With it off, the give is refused with `buy-disabled` and the addon hides the option; a Farm or Craft order still works.
- The bot checks its own bags and mailbox first. It then buys the item at the auction house: guild gold first, within the order's `gold=<copper>` cap, then its own gold (still inside that cap). A Buy order never farms or crafts the item, so when no listing it can afford is found the order stops instead.
- Bought items arrive by mail, and the delivery to the guild bank or your mailbox is the same as for any other order.
- The preview shows the auction house listings and the cheapest price it can see, so you know what the order will cost before giving it.


## States

The order row shows a state and a reason. On a working farm order the reason records why its farm zone last changed: `search` (the zone's spots came up empty), `no-nodes` (every node of the item in the zone is spent or pooled away while another planned zone has one up), `deaths` (three deaths at one place on the way), `dry-zone` (an hour there without the item) or `plan` (the plan no longer lists the zone). So a zone change you did not plan is explained in the row and the addon tooltip.

- The count is what reached the guild bank (or the giver by mail), not what the bot still carries. While an order runs, the carried figure shows items in the bot's bags and mailbox not delivered yet; once handed off (`done` or `mailed`) it drops to `0`, while a `cant` row keeps the last scanned figure.
- A finished order stays visible for a day after it ends, even after the bot takes its next order: the finished row is kept as history until the day-old retention pass removes it, and the dashboard shows it beside the bot's live row. The order window keys its rows by bot, so a bot that took a new order shows only the new row there. A cancelled refund stub is not history. A give the bot refuses before starting (no source, an item it cannot use) drops the bot's previous finished row, so the refusal is not shown beside last round's result.

| State | Meaning |
| :--- | :--- |
| `working` | The bot is crafting, gathering, fishing or buying. A material in the `need` list is one the bot cannot get itself: bring it, mail it, or leave it in a guild bank tab the bots can reach. |
| `working` with reason `needitems` | Nothing else can be sourced: the bot needs the listed materials from you. It resumes when they arrive in its bags, mailbox or accessible guild bank. |
| `working` with reason `deaths` | Three deaths at one place moved the farm leg: to the safest planned zone it can reach and has not already left for deaths (the lowest ground first, never back to a zone a death already moved it out of). When the plan has no other reachable zone for the item, the leg stays and works another spot: the ground around every death on it is refused for the rest of the order, so the camp that killed the bot is not re-armed. With every other reachable planned zone left for deaths already it ends `noprogress` instead of cycling. Clears when the bot reaches the zone. |
| `delivering` | Amount reached, bags full, the working time ran out, or the order was cancelled with stock in its bags: on the way to a guild banker or a mailbox, also when the nearest one is far away. It fights anything that attacks it on the way and carries on afterwards, and free-will errands (idle fishing, an auction or capital trip, a duel) stand down until the order hands off. A walk that keeps dying at the same place changes to a flight, and three more such deaths hand the stock over from where the bot stands instead of walking on; a cancelled order hands over what it carries at once and its row ends once the bags are empty. |
| `done` | Deposited in the guild bank. |
| `mailed` | The bank refused or could not be reached; items mailed to the giver. Reason `bankdenied` means the bank refused the deposit and the mail took the stock. |
| `stocked` | A keep order whose round landed in the bank. Nothing runs; the bot watches the bank and starts a new round when the stock falls below the amount you ordered. |
| `noskill` | The item needs a profession the bot lacks, or its skill is too low. |
| `cant` | No source the bot can use, no planned farm zone it could reach (`noprogress`), no reachable banker or mailbox, no room in the bags (`bagsfull`), or the working time ran out (`timeout`). |

## Dashboard

The web dashboard's **Guild orders** tab lists the same orders. A row shows the item and amount, the bot, the order type in a word, the state, how much has reached the guild bank and one sentence on what the bot is doing now. Opening a row draws the stages for that order type (check the bags, travel and gather for a farm order; reagents, craft and deliver for a craft order), where the bot is, the time it worked, its gold limits and the steps it took. Each stage is checked, current, still to come or failed with the reason in words. A guild picker appears when orders span more than one guild.

## Staying alive on a farm order

A farm order is solo work, so the bot picks safe ground:

- It plans from the world's spawn table: for every place the item comes from it counts how many sources stand there, how likely each one is to give the item, and which creatures live around it. It goes where it expects the most items per minute, the walk there included, so a rich spot a little further out beats a lone node next door.
- It never plans a place inside the other faction's home territory, and only where the ground itself is safe: a place with an elite, with two or more creatures at or above the bot's level, or where the creatures average more than a level above it is left out. It plans only zones whose own ground is not above the bot's level - a low-level animal standing in a high-level zone does not make that zone safe - and ranks the safe ones by the journey the bot would really make - the travel route it knows, flights, boats and walking included - then the nearest spawn, then the lower ground: the item pays the same there while the creatures beside it are weaker.
- If every place the item comes from is too dangerous for the bot, or every source is an elite creature, the order is refused when you give it ("too dangerous for this bot's level", or `elite`), instead of the bot dying there.
- It skips a node with an elite, a creature above its level or a pack beside it, and the ground around every place it has died on this leg: a herb or ore node counts the whole camp it stands in, not only the pulls that reach the node, so a camp that keeps killing the bot is worked at another cluster or not at all. A spot inside the other faction's guarded town is never chosen, and the walk or flight to a zone keeps clear of such a town and of ground above the bot's own level.
- It walks only to a herb or ore spot whose node is there now: a node that belongs to a pool and is not that pool's current spawn, or one already gathered and waiting to respawn, is skipped. A zone whose nodes are all spent or pooled away ranks after one with a live node at a similar journey, and a bot standing in such a zone moves to the next zone with a live node instead of walking dead points. When no planned zone has a live spot, it falls back to any spot in the zone instead of giving the zone up.
- A zone that has already paid keeps the bot through a few empty spots, but not through a dry spell: after twenty minutes of worked time there without a new item it re-plans to the next planned zone, even though it yielded once. The clock starts over with every item it gains, so a zone that is still producing never moves.
- While the order works or delivers, the bot's free time belongs to the order. It still eats, drinks and rests when it must, and answers anything that attacks it, but vendoring, exploring, idle wandering and other errands stand down until the order hands off; the walk to the zone is not spent detouring to a vendor.
- Three deaths without a new item send it on. Inside the planned zone they count at one place: a new spot starts over, and three at the same place move it to the safest planned zone it can reach and has not already left for deaths, never back to one a death moved it out of; when the plan has no other reachable zone it stays and works another spot instead of ending the leg, and the ground around each death is refused for the rest of the order. Outside the planned zone every death counts toward one approach verdict, because another plan entry lies behind the same road: after three the order changes the way it travels instead of changing the plan - it boards a flight from a flight master of its own faction, even when the landing only saves a little walking - and the place it died at is left out of later spot picks. A second approach verdict on that road ends the leg noprogress; a bot that finally reaches the zone starts its death count fresh. The delivery walk obeys the same road rule: three deaths while carrying the stock to a banker or mailbox force a flight, and three more after that mail the stock from where the bot stands.
- A fight near a node does not scare it off: only a creature that is already on the bot or would pull it makes it leave, and a creature well below the bot's level never stops it. A mob that does attack it is killed first and the node is worked afterwards, so a low-level wanderer no longer blocks the whole order.
- It stands still for a gathering cast, so the server cannot cut it off for moving, and a cast the server ends without giving the loot is cast again on the same node. A node that still will not give its loot is left alone for a few minutes instead of standing on it again and again.
- While it heals from a death (the resurrection sickness the spirit healer gives, or below half health) it rests and starts no fight; only a creature that attacks it is answered, and it eats and drinks back to health. The order shows "recovering" meanwhile. When its planned zone is elsewhere it does not wait the sickness out in the camp that killed it: it walks (or flies) on to the zone while it heals. Deaths are counted from wherever it fell, so a route that keeps killing it is left instead of walked again.
- An order bot runs back to its body instead of taking the spirit healer, so a death on the job does not cost the ten minutes of resurrection sickness at half strength. A body it cannot reach, or one lying in the pack that killed it, still sends it to the healer after the usual short wait.
- The post-death rescue that moves a bot to easier ground never takes an order bot to another continent: it is moved within the land it is working, so the planned zone stays reachable.

## Where the bot gets items

For the ordered item, the bot checks its own bags and mailbox first. A farm order then works the nodes of its planned zone: it gathers a node in reach while it stands in that zone and otherwise travels there first, so a node on the way never pulls it off the trip. It fishes, hunts the animals that can be skinned for a leather item, or kills the creatures that drop a trade good (cloth, meat and other parts). It fishes only in water whose area really yields the item at a useful chance, so a herb that only turns up in a catch now and then is never fished for; when the item's source is not where it stands, it plans a zone for the item on its own continent, travels there through the normal travel layer, flying from the flight master nearest the zone when the zone is far, and works the spawns. The plan only offers a zone the travel layer can enter now: a route it can neither walk nor fly is not shown as a choice. A drop zone's creatures must not be more than two levels above the bot; ones well below it still count, and the shortest journey by the route the bot would take is tried first, the lowest safe zone breaking ties. In the zone the bot targets the item's own creatures around its spot (hostile or neutral, never friendly) and loots their bodies instead of grinding whatever else is nearby. It stays with the zone while it travels and works it once there; it moves on to the next planned zone only when that zone's spots run dry, or an hour passes there without a new item, or three deaths there go without a new item. A slow walk is not a dry zone: the bot keeps the zone it picked instead of burning through the plan, and when the plan is used up the order ends `cant` with reason `noprogress` instead of sitting still. A zone across the sea is not chosen while a zone on the bot's continent exists, and an item whose only farm zones are across the sea ends as no source: the bot does not cross. A bot grouped with a player travels for its order too: while the trip lasts it walks its own route and follows its master again when the order stops. A craft order takes a missing reagent from the guild bank first, then crafts what it can, buys a missing item or reagent on the auction house, and only gathers a node when buying is not possible. A material none of those can get goes on the order's [need list](#need-list) instead of ending the order; the bot keeps working the other materials until nothing but the list is left.

The guild bank serves a craft order's reagents, never the finished item: a farm or buy order does not take its own item out of the bank. A banker in reach (300 yards) is used at once; otherwise the bot walks to a guild banker on its own continent, like a finished delivery, and withdraws the reagent there. With [`AiPlayerbot.GuildOrderBankWithdraw`](../server/settings/guild-orders.md#aiplayerbotguildorderbankwithdraw) off, the bank is not read for reagents at all. A tab the bots' rank may not withdraw from, or a spent daily withdrawal allowance, is not retried every tick: the order keeps the bank off for ten minutes and works the other sources meanwhile.

Auction purchases spend guild gold first, up to the order's `gold=` cap, then the bot's own gold (also within that cap). The bot draws the guild gold at a guild banker near the auction house, in one visit per purchase; whatever it does not spend is paid back into the bank on its next banker visit. Bank gold is used only for an order that carries a `gold=` cap, that you gave while your guild rank could withdraw gold, and whose giver still holds that right: the officer-notes right that lets you give orders is not the same permission, and a demotion or leaving the guild stops the draw at the next banker visit. With [`AiPlayerbot.GuildOrderBankGold`](../server/settings/guild-orders.md#aiplayerbotguildorderbankgold) off, without a `gold=` cap, without that right, or when the bot rank may not withdraw guild gold, it uses its own gold only. Purchases also walk away from listings far above the item's usual price, so an order without a `gold=` cap cannot overpay.

The bot buys only what the order still lacks. It takes the cheapest per unit among the listings that can cover the miss, and one stack larger than the miss is bought whole, with the surplus posted back at the larger of the bought unit price and the current lowest listing for the normal 8 hours. The sale gold or the returned stack arrives by mail and is paid into the guild bank afterwards, even after the order itself is finished. An auctioneer it cannot reach within two minutes of arriving in the city (or within twenty minutes of walking there) ends that attempt with reason `noauctioneer` instead of trailing it; a reagent's auction trip is tried at most twice per order. A bot that is out in the world when its order needs the auction house flies to the nearest counter of its faction's house (the same trip an enchant order makes to its capital) instead of handing the reagent on as unsourceable; a bot that may not be moved — in combat, inside a dungeon, or grouped with a player — keeps the normal walk limits.

When its bags are full and it has none of the ordered item, a farm order throws out grey or white junk to make room: grey before white, cheapest stack first, and never green or better items, quest items, tools, ammo, reagents a spell it knows uses, its hearthstone, keys or bags. With nothing it may throw out, the order stops at once as `cant` with reason `bagsfull` instead of idling at nodes it cannot loot. When it already carries some of the ordered item, a blocked node or skinnable corpse sends it to deliver what it has instead of waiting for the amount. With no banker or mailbox within reach it walks to the nearest one as `delivering` with reason `bagsfull`, rather than ending `cant`. If that room-making destroys an item on one of your own alts playing on its own, the alt tells you by whisper.

## Need list

When the bot and its other sources cannot get a material, that item goes on the order's need list right away. The order does not fail: it keeps working the other materials and the intermediates it can craft.

- The bot whispers you once when the list gains an item or asks for more: what it still needs and how many.
- A farm order never puts its own item on the list: that is the work it was given. When it can find no way to farm the item, it ends `cant` with reason `nosource` instead of waiting for you to bring it.
- Only when nothing but the listed items is missing does the order wait as `waiting` with reason `needitems`. The order row shows the item counts to bring.
- Bring them by trade, by mail, or by putting them in the guild bank. The list shrinks as they arrive in the bot's bags, its mailbox or an accessible guild bank; when the list empties the order resumes by itself.
- A parked order also re-checks its sources every ten minutes, so a restocked vendor or a new listing can resume it without you.
- A bot that logs back in mid-order resumes the order within seconds, once its brain is up again; it does not sit out the ten-minute recheck.

## Sub-orders

A craft order that still cannot source a reagent after trying its own bags, mailbox, guild bank, the auction house and nearby nodes asks another bot of the same guild to supply it. The parent keeps working the rest of the order while the child runs.

- The parent farms a reagent itself whenever it can; another bot is asked only for what the parent cannot reach.
- The other bot must be idle: no running order and no keep order watching the bank. It must also either know the recipe or be able to reach the item now (a herb or ore node in sight, a fishing spot, a planned zone of skinnable animals or of creatures that drop it, or the item already waiting in its mailbox). A gatherer is preferred over a crafter, because crafting a raw material walks its own recipe chain.
- Each request becomes a child order in the same list, indented under its parent; the addon reads the parent column and draws the child below it. A branch is at most three levels deep (the top order plus two levels of children; [`AiPlayerbot.GuildOrderSubOrderDepth`](../server/settings/guild-orders.md#aiplayerbotguildordersuborderdepth) changes the limit), and one item never appears twice in a branch.
- A child hands the reagent over by the fastest route: when it stands beside you, the bot trades it; when a mailbox is closer than the guild bank, it mails the reagent to the crafting bot; otherwise it deposits into the guild bank. A banked reagent is not left behind: the crafting bot walks to a guild banker on its continent and withdraws it, then crafts. If the guild has no usable bank (no tab, or the bot cannot withdraw there), the reagent goes bot to bot by trade or mail instead.
- Several components can be delegated at once: while one child runs, the parent sources or delegates the rest of what it misses. A parent with nothing else to do waits for its children instead of ending `cant`. A child that still cannot supply the item ends the parent's search for that one item: it joins the parent's need list, the order keeps running and works its other components, and the need column shows what it still misses. The player may then bring the item, as with any other need-list entry.
- Cancelling a parent stops its unfinished children. A child that already carries its share in its bags detaches from the branch instead of vanishing and still delivers that share to the guild bank (or by mail). A child may run its own sub-orders, one level deeper, up to the limit.
- `.tb guildorder reassign <child> <newBot>` moves a child to another idle guild bot and picks craft or farm for that bot from the recipe it knows. The addon's Reassign button does the same. Items the old bot already made for the order travel with it: the new bot counts them as done instead of making a second set, and the old bot delivers what it holds to the parent (or to you by mail) before it is free again.

With [`AiPlayerbot.GuildOrderSubOrders`](../server/settings/guild-orders.md#aiplayerbotguildordersuborders) off, a craft order never asks another bot and a reagent with no source behaves as before.

## Delivery

When the amount is reached, the bot hands the items in at the nearest delivery point on its own continent: a guild banker when the guild has an unlocked tab its rank may deposit into, otherwise a mailbox. A mailbox counts only when it is safe for the bot's faction: one inside the other faction's home territory or beside its town guards is skipped, so a bot working in the field does not walk into an enemy camp for it. If neither is within reach it walks there first, so an order filled out in the field still delivers instead of stopping with the stock in its bags. When a farm order runs out of places to farm (`noprogress`), it still hands over everything it gathered before the order ends, exactly like a finished order; that stock never goes to a vendor. A far point is flown to when the bot can: it walks to a flight master and rides to the master nearest the point, rather than crossing hostile ground on foot, and a mailbox it cannot fly to is passed over while a reachable one exists. The walk stays on its chosen point while the bot keeps closing the distance, so a fight or a death on the way does not send it to a farther mailbox. The bank must be unlocked and have a tab the bots' rank may deposit into; otherwise the bot mails the items to you. A bank that refuses the deposit and a mail that then takes the stock end the order `mailed` with reason `bankdenied`, so one row tells you why it went by mail; a plain mailbox delivery is just `mailed`. Order stock mailed to you (or to the parent bot of a sub-order) arrives at once, without the one-hour delay of a player letter carrying an attachment.

- The bank may get a few more than ordered: deposits move whole stacks.
- Items spread over several stacks leave in one pass, one mail per stack, so the order finishes without waiting for another trip between stacks.
- If neither a banker nor a mailbox exists on the bot's continent, the bot mails the stock from where it stands instead of ending the order: a bot that already carries the items is never refused for travel. The same fallback applies when the walk to the point runs through ground above the bot's level and no flight can shorten it: the point is dropped, the next reachable one is tried, and the stock is mailed from where the bot stands rather than walked through the corridor.
- While it walks a delivery, the bot answers anything that attacks it and then resumes the same walk toward the same point. The walk is not interrupted by its usual free time (idle fishing, an auction or capital trip, a duel from another bot): those stand down until the order hands off.
- Cancelling an order that is already delivering does not stop that hand-over: the stock the bot carries still reaches the guild bank or your mailbox, and the addon tells you so.

## Enchant orders

An enchanter bot puts one permanent enchant on your own item, from real materials, meeting you in its capital (Stormwind for the Alliance, Orgrimmar for the Horde). Any guild member who may give orders may ask for one.

Give the order in the addon: search the enchant (the window lists the permanent enchants an enchanter in the guild knows), pick the slot and the spell, and send it. The order takes the same options as the other types:

- **Hours:** `1`-`24`, or `inf` for no time limit (the default). The clock counts gathering time only, pauses while the bot waits for Meet and stops once you trade materials over.
- **Gold cap:** `gold=<copper>`, stored and shown on the order. An enchant order never spends gold: it uses the reagents in its bags and waits for the rest at the materials trade.
- **Materials you bring:** `bring=<item>,<item>` names the spell's own reagents you will hand over yourself. The bot never sources reagents; anything missing from its bags waits as `waiting` with reason `needitems`, and you bring it to the materials trade.

The bot reserves the spell's reagents while the order runs, so it never sells, auctions, disenchants, mails away or uses them. While it works or waits, the row is `working` or `waiting`; when one cast's materials are together it turns `ready` and whispers you to meet. If you never meet, the order stays `ready`; the hours limit only runs while the bot still gathers or waits for materials, and ends the row as `cant` with reason `timeout`.

An unfinished enchant order blocks other givers: a new order on that bot is refused `busy` ("<Bot> is busy with an enchant order for <Giver>."). You may always replace your own order, and the guild master (or a rank that may remove members) may replace anyone's. The order store and lifecycle are the same ones the GameMaster command uses.

## Meet (enchant orders)

Press **Meet** in the addon once your enchant order is ready and you stand in the bot's capital. Only the giver who placed the order may press it.

- Outside the capital the bot answers "Meet me in Stormwind." (or Orgrimmar) and stays where it is.
- While the bot is in a dungeon, raid or battleground, or grouped with a real player, it answers "I'll come when I'm out." The request is kept and it comes when free.
- While the bot is still gathering it answers "Still gathering, I'll tell you."; the request is kept.
- Otherwise it answers "On my way.", teleports back to the capital inn if needed and walks to you.
- A meeting that ended without the enchant blocks the next Meet for a few minutes.

When the trade opens, put your item in the **Will not be traded** slot and accept. The bot enchants it and hands it back in the same trade. If materials are still missing it takes them first in a materials trade (anything else, or gold, is refused); hand over only the spell's reagents. If the item already carries an enchant the bot asks you to bring a clean one. The order ends `done` once the enchant is verified on your item. Reagents you hand over that the cast does not use come back to you by mail, also when the order is cancelled or times out.

The Meet request is not stored: press Meet again after a server restart or a relog.

## Guild bank access

Every bot that joins a guild with at least one real player is moved to the guild's **bot rank** (the lowest by default), so all bots share one rank.

- **Your promotions stay:** promote or demote a bot in the normal guild window and it keeps that rank, also after a restart. A later rank change made in the addon moves every bot.
- **Tab 1 is the bots' tab:** the bot rank is granted view, deposit, withdrawal and the largest daily withdrawal allowance the field holds on every bought tab, without lowering a right or a positive limit you already set on that rank. The grant goes through the guild's own rank settings and applies while the server runs, as soon as the guild master is online: a guild whose master is a bot buys tab 1 itself (100 g from the guild bank, the master deposits the shortfall), and when a player opens a tab the bots' rank is opened on it the next time a guild bot passes. A player-owned guild is never bought a tab. The server keeps the grant on every start, so do not keep valuables in a tab you opened to the bots.
- **More tabs:** the grant covers every bought tab, so open another tab and the bots' rank reaches it too, for deposits and for an order's missing reagents.
- **Same rules as players:** the tab's permissions belong to the bot rank itself. The guild master always has full bank rights; other ranks keep whatever you set for them, so open the tab to those ranks too if their members should use it.
- **Guild gold:** orders with a `gold=` cap draw gold from the guild bank when [`AiPlayerbot.GuildOrderBankGold`](../server/settings/guild-orders.md#aiplayerbotguildorderbankgold) is on, the bot rank has the withdraw-gold right, and the order's giver had that right when giving it and still holds it. Auction purchases spend it before the bot's own gold; unspent gold is repaid at the next banker visit.

The addon shows the bot rank and the tabs it can reach in the order window's header. The header turns red when a bank tab is closed to the bots; open it (or pick a higher rank) before giving orders that need the bank. Guilds without an unlocked bank show no tabs.

The switch is [`TortoiseBots.World.GuildOrderBotRank`](../server/settings/guild-orders.md#tortoisebotsworldguildorderbotrank); with it off, every rank is left alone.

### Running the bank work on demand

Whisper an order bot `gbank` (or `gb`) while it stands beside a guild banker and it runs its pending bank work now instead of waiting for its next tick: it repays guild gold it still holds, finishes a planned guild-gold withdrawal for an auction purchase, and deposits the ordered items it carries. Collected relist value is not part of this build (it keeps no relist ledger). The word never walks the bot, so a bot away from a banker answers `no banker nearby` and stays put; when a guild bank is in sight but out of reach the answer names the distance (`no banker nearby (nearest 47 yd away)`). `no guild` and `no pending bank work` are the other refusals. The deposit goes through the same core bank handlers as an ordinary delivery, so the bot rank's tab rights and the daily gold limit still apply: a tab the rank may not use answers `guild bank denied`, and the items then go by mail with `bank denied, mailed ...` in the same line. Only the bot's owner or a GameMaster may use the word. The personal bank word is on the [Whisper Commands](commands/whispers.md#banking) page.

## Who may give orders

You must be a real player in the bot's guild, and your guild rank must be allowed to edit officer notes (set in the normal guild rank settings). Anyone else gets an error. Notes are only the permission check: orders are given in the addon, and anything written in officer notes is ignored.

Orders go to bots in your guild: the guild's own bots and your own alts playing as bots. A hired companion takes none, even when it is in your guild; it stays with your party.

## Known limitations

- A farm order only plans a zone on the bot's own continent: an item found only across the sea is refused `nosource` up front instead of sending the bot on a crossing it cannot make. A bot told to `stay` or `guard` keeps its place: with no node, water, skinnable animal or dropping creature in sight its farm order ends `cant` with reason `nosource`, so release the stay (whisper `follow`) and give the order again. A bot that follows a player but is not free to leave for a trip (it still wanders, or the player told it to `stay` or `guard`) refuses the give up front with `grouped`; whisper `follow` and give the order again. While it walks an order route a grouped bot stops following you and follows again when the order hands off; until then the server does not snap it back to you, so it can be a long walk away while it works.
- A bot that cannot reach any banker or mailbox still delivers: it mails what it carries from where it stands. Only a recipient the server refuses (for example a giver who is not a bot and has left the guild) ends the delivery `cant`.
- A shop or auction trip can still take the bot on a long walk. A bot that is in combat, in a dungeon or grouped with a player is not moved to the auction house for an order; bring it to a city if the order needs something from there.
- A surplus the bot could not post back on the auction house (no counter, no money for the deposit, the auction house refusing) stays in its bags; it is not banked automatically.
- A buyer who takes only part of a relisted stack settles the ledger with that sale's gold; the rest of the listing is left to normal mailbox handling rather than paid into the bank.
- If a bot reports `bankdenied` even though the tab looks open, check the bot rank shown in the order header and the tab's daily withdrawal allowance for that rank. A refusal keeps the bank off that order for ten minutes; after that it tries once more, and a tab you open is picked up without a restart.
