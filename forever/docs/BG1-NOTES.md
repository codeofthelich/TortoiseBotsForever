# BG1: battlegrounds, queue, join, leave, death (round BG1)

`BATTLEGROUNDS-SPEC.md` round BG1. The round sits behind `TortoiseBots.Bg.Enable` (default 0). Nothing in it needs a core change: every
call is a public `WorldSession`/`Player`/`BattlegroundMgr`/`ScriptMgr` member the core itself uses.

## What it does

- **Fill a human's queue** (`host/bg/TbBgQueue.cpp`, 5 s while a non-bot session waits): free pool bots of the *human's* bracket and
  faction are queued through `WorldSession::JoinBattlegroundQueue` until each side holds `HumanBgSideTarget(min, max)` — uninvited
  queue plus invitations still in flight, because the core's `GetQueuedPlayersCount` skips invited groups. At most 5 bots per side
  per check. `TortoiseBots.Bg.MinPlayersPerTeam` (default 5) is the module minimum, because the pinned core's BattlemasterList rows
  for 489/529 say 1 per team. A side still short after 180 s gets one system line to the waiting humans (`have of target`). A queue
  whose other side has no bots at all is left empty instead of holding a half match.
- **Creation veto** (`WorldScript::CanCreateBattleground`, the core's own hook, called after its free-slot fill): the core starts a
  match as soon as each side reaches its own minimum (1), so the hook holds a new instance back while a human waits and the fill can
  still reach the target. Once the target is held (or the 180 s deficit window passed) the instance starts; the core's free-slot fill
  then invites the waiting bots into it. A bracket with no human and only the module's bots never creates an instance unless
  `Bg.Autonomous` is on (D4.3). Every fill pass also calls `BattlegroundMgr::ScheduleQueueUpdate` for each bucket with a human demand
  or a module-queued bot, because the core re-evaluates a queue on a join, a decline, a leave and an invite timeout — never on an
  accept, which left the bots waiting after the human entered with nothing to move them.
- **Accept** (`PlayerScript::OnBattlegroundInvite`): after a rolled 2-8 s, through the typed `CMSG_BATTLEFIELD_PORT` packet and
  `HandleBattleFieldPortOpcode`; the D4 refusals that still matter at that moment are re-checked, the caps too (they count every bot
  the module holds). A dead or fighting bot still accepts (the core revives a dead accepter and combat does not block entry). A bound
  bot accepts only after its human has **entered** the instance (`Battleground::GetPlayers()`, not merely been invited); if the
  human never gets in, the invitation is declined one margin before the core's 90 s invite window ends (`INVITE_ACCEPT_WAIT_TIME`). A free bot follows the same
  presence rule for any human: it enters only an instance a human is **inside**, and gives the slot back at the end of the
  invite window if none arrives. An invited human does not count (his invite can lapse, leaving the bots alone in the
  instance).
- **Queue cleanup**: a bot *the module queued* that got a master or a run leaves with the core's own
  `BattlegroundQueue::RemovePlayer` + `RemoveBattlegroundQueueId` pair, which also schedules the bucket's update. A module bot whose
  bucket lost its human leaves after a 10 s grace (`why=no-human`), and any queue entry older than 9 min is dropped
  (`why=queue-timeout`), so a pool session never waits in a queue forever. A bound bot a human's group queued follows that human:
  when the human cancels his queue, logs out or unbinds it, the bot leaves the queue at once (`why=master-gone`); the core's own
  leave of bound bots runs only on the human's `CMSG_BATTLEFIELD_LEAVE` inside a match, so without this the bot would stay queued
  with no human and no end. Only a *running match* holds a bound bot's logout (`TbBotMgr`); a queue entry never does.
- **Leave**: a free bot leaves `STATUS_WAIT_LEAVE` after a rolled 10-30 s (`LeaveBattleground()`) and an unfinished match only at
  `Bg.MaxMinutes` (`LeaveBattleground(true, true)`, no Deserter, D5). A bound bot leaves with its human (the core does that), or after
  60 s in an instance its human never reached (`why=master-gone`, no Deserter). The pool scheduler holds a bot's session only while it
  is *inside* a match (its rolled end is deferred); a queued bot holds nothing — its entry leaves with the session and the fill queues
  another. MaxMinutes is also what lets `.tb pool stop` finish.
- **Death**: a dead bot in a WSG/AB releases at once (typed `CMSG_REPOP_REQUEST`) and only treats the release as done when the core
  set the ghost flag; it queues at the nearest area spirit healer (walking into the core's 20 yd range if it must) and waits for the
  wave, reading the core's own `GetSpiritHealerGUID()` rather than a cached flag. W1's `GhostRescue` is off inside a battleground.
- **Data**: `host/bg/TbBgMapData` loads the flag stands (179830/179831), the five AB node banners (180087-180091) and both start
  locations from the core's spawn store and world-safe-locs rows at boot; a missing one turns that map off with one error line. No
  position is typed in: the only float constants live in `policy/bg/BgLimits.h`.
- **Status and events**: `.tb bg status`, `.tb bg events [since=N]` (TB-COMMANDS section 22).

## R3: the random battleground queue (list 32)

`TortoiseBots.Bg.Maps` accepts `random`, the core's random battleground queue (SharedDefines `BATTLEGROUND_RB = 32`). The module
never picks the map: `CreateNewBattleground` builds the instance from a weighted pick of the core's list and keeps the queue id 32
(`Battleground::GetQueueID().BattlemasterListId`), while `Battleground::GetTypeID()` is the picked map's list id. So:

- `host/bg/TbBgMapData` grows a fourth entry, `BgMapKind::Random`, whose `mapId` is the list's first map (the core reads a random
  queue's bracket from it). Its `randomMaps` are the maps the core can pick (template present, game data present, as `GetRandomBG`
  filters). Random is off, with the first reason in its one log line, unless the template exists, has maps, is not `InternalOnly`,
  is not disabled, and every playable map is a map this round manages and has enabled; a list whose largest minimum does not fit
  its smallest side is off too, since one side target serves every pick. `BgMapByMapId` skips the entry, so a WSG match on map
  489 never reads as random.
- `Bg.Maps` membership is config, not data: random is played only when `random` **and** every map of `randomMaps` is listed too,
  because one unlisted map would hand a random pick to a map the fill never queued for. `.tb bg status` names the missing one.
  Taking that map back out (while `random` stays listed) drains list 32 the same way, and a queued or invited bot whose map is no
  longer played leaves instead of accepting.
- `TbBgQueue.cpp` asks `MatchListId(bg)` (`GetQueueID().BattlemasterListId`) everywhere it used `GetTypeID()`: tracks, caps,
  `DemandInInstance`, the drain and the status line. A random track therefore keys on 32 and the picked map is read through
  `BgMapByMapId(bg->GetMapId())` for objectives and scores. The core's invite hook names the picked map, not the queue, so the
  hook resolves the bot's own queue record (`InvitedQueueType`) before it reads `PlayedMap`.
- The random bucket's target is the largest of its maps' effective minimums (`BgSideMin` per map), capped at the smallest full
  side, then passed through `HumanBgSideTarget`. Single-map queues keep their old path.

## Pure half (core-free, tested)

`ai/playerbot/policy/bg/`:

- `BgIds.h` — the maps (489/529), list ids (2/3/32), GO entries, world states; `forever/tools/test_bg1_wiring.py` greps the pinned core.
- `BgQueuePolicy.h` — D4 eligibility in the spec's order, D5's queue cleanup and follow rule, and the bucket rules the host reads
  every pass: `BgSideNeed` (queued and invited count), `BgVetoCreate` (the creation veto), `BgAcceptEligible` (the refusals that
  still matter at accept), `BgAcceptCapsOver` (an invitation enters an instance that already exists: only Bg.MaxBots is re-read,
  never the instance cap), `BgCapsOfTracks` (D9: every held bot counts; a running match is identified by its instance and a queued
  bucket is a separate reservation, so a match running in the same bracket does not pay for a new queue; a leftover entry whose
  humans are already inside reserves nothing, and only the fill's own bucket is exempt), `BgBoundQueueHeld` with
  `BgHumanInTrackMatch` (only the human's entry into this track's own battleground and instance holds the queue), `BgQueuedDrop`
  (orphan grace and hard timeout), `kBgDeficitMs`, `BgDrainKeepsActiveMatch` (only the match a bot is inside keeps its slot when
  its map is dropped), `BgRandomSideMin` (a random queue's target: largest minimum, smallest full side), and `BgSideMin` with
  `BgBucketCanMatch`, `BgPlanFill` and `BgChargeBucket` (the floor the core starts at,
  what the shared bot cap can pay for, and what a cap lowered under reservations already made hands back).
- `BgJoinLeavePolicy.h` — the accept and leave rolls, `BgHumanEntryInviteAnswer` (a free bot needs a human inside its instance, a
  bound bot its own human; no "invited" input), `BgInviteDeadlinePassed` and `BgMasterLeave` with `kBoundMasterGraceMs`.
- `BgLimits.h` — the only float constants.

## Tests

```
g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_bg_queue_policy.cpp       # 60 checks
g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_bg_bucket_policy.cpp      # 119 checks: need/veto/drop/accept/caps/leftovers/follow/AV target/random target/capacity/bot budget/charge/drain
g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_bg_join_leave_policy.cpp  # 8234 checks: rolls, invites, MaxMinutes, master grace
g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_pool_schedule_policy.cpp  # the BG hold and the stop skip
g++ -std=c++17 -O1 -Wall -Wextra tools/test_human_bg_demand_policy.cpp              # the min-5 case (reuses the shared policy)
python3 -m unittest forever.tools.test_bg1_wiring                                   # the wiring pins (32 tests; the core-text pins skip without a checkout)
BG_MUTATE=1 python3 -m unittest forever.tools.test_bg1_wiring                       # each pin fails on its own mutation (77)
python3 forever/tools/slice_gen_context.py --check                                  # clean
```

The pure cases are the ones that can fail before their code exists; the host paths (demand bracket, caps snapshot and own bucket,
orphan drop and bound follow including the human's own battleground, veto wiring, bound-master enter and leave, the presence rule
for invitations, the managed-map join gate, the pool-capacity and bot-budget gates, the slot-based reload drain, map off
reason) are pinned on the source
text, and `BG_MUTATE=1` reverts each guarantee in turn and requires the suite to fail (67 mutations). The
`test_human_bg_demand_policy.cpp` case exercises the shared `HumanBgDemandPolicy.h` that BG1 reuses rather than new code.

Gates: module ON and OFF (`-DTORTOISEBOTS_SLICE1=ON|OFF`), the full `worldserver` link, and `tbf-premerge`. The audit note
The round's audit note carries the R0 facts used and the live checks the lead's queue still owes (L-Q).
There was no live run in this round.

## R1: Alterac Valley fill (issue #303, round 1)

AV is the third map of the same round and needs no new mechanism: `BgMapKind::Av`, a third entry in the map switches and
`policy/bg/BgIds.h` ids (map 30, list 1, the nine classic banner entries, `300000 + node*10 + state`, Drek'Thar 11946 / Vanndar
11948, scores 3127/3128) are enough. It is **off** in the shipped `Bg.Maps` (`"wsg,ab"`); an operator adds `av`.

- **Data** (`host/bg/TbBgMapData`): one pass over the game object store takes the smallest spawn id per node among the banner
  entries, decoding the node from `spawnGroupData->groupId` with the core's own rule (`GetSpawnEvent`:
  `(groupId - 300000) / 10`); one pass over the creature store finds both generals. Fewer than 15 nodes or a missing general
  turns the map off with one error line, like a missing flag stand.
- **Only when listed** (`host/bg/TbBgQueue.cpp` `PlayedMap`): the join, invite and bound-bot pick-up paths now require the map to
  be listed in `Bg.Maps`, not merely loaded. AV's data loads at boot on every server, so the old `map->enabled` test would have
  answered AV invitations and tracked bots on an AV queue the operator never asked for.
- **Minimum** (`policy/bg/BgQueuePolicy.h` `BgSideMin`, `host/bg/TbBgQueue.cpp`): the bucket target is now the module minimum
  raised to the core's own match minimum and capped at the team size. AV's row asks for 10 a side, so it is filled to 11 (10 plus
  the one-bot margin) even when `Bg.MinPlayersPerTeam` is 5; WSG and AB keep their existing target (their row says 1).
  `TortoiseBots.Bg.Av.MinPlayersPerTeam` (default 10, 0-40) is AV's own module minimum. `MaxBots` stays 50: a 10 v 10 AV holds
  22 bots for the fill.
- **Status**: `.tb bg status` prints `av_min_per_team=` and the `av map=30 list=1 ... nodes=15` line, and an AV instance's score
  comes from world states 3127/3128.
- **Short pool** (`policy/bg/BgQueuePolicy.h` `BgBucketCanMatch`, `host/bg/TbBgQueue.cpp` `ReleaseBucketReservations`): a bucket
  is filled only while both sides can reach the core's own minimum from what the queue already holds and what the pool offers.
  AV's ten a side is the floor the core starts at, so a queue that can never reach it takes no bots (and gives back the ones it
  holds, `why=unfillable`): a WSG or AB queue in the same level range keeps those candidates instead of waiting behind a match
  that cannot start. R2 adds the bot cap to the same answer (`why=max-bots`).
- **Reload** (`host/bg/TbBgQueue.cpp` `DrainMap`): dropping a map from `Bg.Maps` on `.reload config` drains that map's
  queue slots (`why=map-off`): a waiting bot leaves through the core's pair, an invited one declines through the port handler, and
  a bot already inside keeps playing its match. R2 makes the drain read the bot's own queue slots, so a bot tracked under another
  map leaves too.
- **Living with another bot module**: on a server that also runs Karrz's Playerbot module, keep `Bg.Enable = 0` and let that
  module run its own AV fill; the core's `Playerbot.Bg.Av.MinPlayersPerTeam` key is that module's, and the module never sets it.
- **Not in this round:** AV tactics (BG/R2: node assaults, defends, generals) and the random queue (R3). An AV bot fights what
  attacks it and follows the normal queue, join, leave and death paths.

Tests: the AV target and pool-capacity cases in `test_bg_bucket_policy.cpp`, `AvNodeOfSpawnGroup` in `test_bg_queue_policy.cpp`,
and `test_bg1_wiring.py` tests 26-31 (core-text pins for the id set and the banner SQL, `av` parse and default, `BgSideMin` in the
bucket, the 15-node/general off rules, the capacity and bot-budget gates with their releases, the slot-based reload drain) with
their mutations.

Live rows owed (test server, `Bg.Enable = 1`, `Bg.Maps = "wsg,ab,av"`, at least 11 pool bots per faction at level 51-60):

1. the boot log shows `map av (30, list 1) ready: 15 nodes`;
2. a level-60 human queues AV: within 60 s each side holds at least 10 queued players and the match is created;
3. the bots enter after the human, and `.tb bg status` shows the instance with humans and bots per side;
4. a killed bot releases and comes back on the spirit wave;
5. at the end, or at `MaxMinutes`, every bot is out within 30 s without Deserter.

There was no live run in this round.

## R2: bot cap and reload drain (issue #303, round 2)

Two fixes on top of R1; the fill's live behaviour is unchanged (AV still fills ten-plus a side, `av` off leaves WSG/AB alone).

- **Shared bot budget** (`policy/bg/BgQueuePolicy.h` `BgPlanFill`, `host/bg/TbBgQueue.cpp` `FillHumanQueues`): the fill pays the
  D9 caps into the same feasibility answer as the core minimum. `Bg.MaxBots` minus the bots the module already holds is the budget
  one bucket may spend; both sides' shortfall to the core's minimum (ten a side on AV) must fit it, and each side is then filled
  up to its target need with the margin last. A bucket that does not fit reserves nothing (or gives back what it holds,
  `why=max-bots`), so a cap of ten can no longer be spent on one AV side that still cannot start and leave a WSG or AB queue in
  the same level range without bots. The release drops each released bot's track with its queue entry, so the pass's cap
  view (`tracks = TrackFacts()`) stops counting it and the demands after it read the freed capacity instead of an exhausted cap.
- **Reload finds every slot** (`host/bg/TbBgQueue.cpp` `DrainMap`, `HoldsQueueSlot`, `QueueInvited`): the drain used to select
  bots by the single map their track kept. The core holds up to `PLAYER_MAX_BATTLEGROUND_QUEUES` slots per player and a later
  group join overwrites the tracked one, so a human who queued his group for AV and then for AB left the bot with a live AV slot
  under an AB track: dropping AV missed it, and the AV invitation the module now ignores went unanswered. The drain now looks at
  every tracked bot's own slots and the core's queue record for the dropped map, declines an invitation there, removes a waiting
  entry through the pair with that slot's own bracket, and leaves the bot's other queues (and a track that follows another map)
  untouched.

Tests: `BgPlanFill` cases in `test_bg_bucket_policy.cpp` (the cap-of-ten AV, both core minimums before the margin, a tight and an
ample budget, a side already at target), and `test_bg1_wiring.py` tests 30-31 with `test_fill_budget_mutation`,
`test_fill_budget_rule_mutation`, `test_fill_release_accounting_mutation`, `test_map_drain_slots_mutation`,
`test_map_drain_tracked_only_mutation` and `test_map_drain_bracket_mutation`.

There was no live run in this round.

## R3: lowered cap, invitations in flight, a queue held while playing (issue #303, round 3)

Three edge fixes on top of R2. The fill's live behaviour is unchanged (AV still fills ten-plus a side, `av` off leaves WSG/AB alone)
and no key changed.

- **A lowered cap is charged to the bucket** (`policy/bg/BgQueuePolicy.h` `BgChargeBucket`, `BgBucketFacts.heldBots` and
  `.queuedBots`, `host/bg/TbBgQueue.cpp` `FillHumanQueues` and `ReleaseBucketReservations`): the plan only knows what a bucket still
  needs, so `.reload config` lowering `Bg.MaxBots` under reservations already made left them all queued (a full AV waits at the
  minimum, needs nothing more, and fits any budget). The bucket's own bots are now charged against what the cap leaves it after
  every bot held elsewhere; when the bots it cannot take back (humans, other queues' bots, invitations in flight) no longer fit, the
  whole bucket is handed back, and otherwise exactly the margin above each side's core minimum is, side by side, so a pair that can
  still start keeps its bots. The release takes at most that per-side count; a null count still takes everything.
- **Invitations in flight do not close the gap to a new match** (`BgPlanFill`, `BgBucketCanMatch` and the fill call): the core's
  `CheckNormalMatch` skips a group whose `IsInvitedToBGInstanceGUID` is set, so a player already invited to another instance cannot
  be selected for the new one. `BgSideHeld` (and so the target and overfill guard) still counts invitations; the shortfall to the
  core minimum and the budget now read the uninvited queue only, so a bucket cannot spend the cap on a match that is one player
  short of what the core can select.
- **The reload drain keeps only the match the bot is inside** (`BgDrainKeepsActiveMatch`, `DrainMap`): the core removes only the
  queue a player enters (`BattleGroundHandler.cpp:527`) and keeps every other slot until he leaves that match
  (`Battleground.cpp:1035`), so a bot playing Arathi Basin can still hold an AV queue slot. The drain used to skip every bot inside
  any match; it now skips only a bot inside the dropped map's own match and empties its slot for the dropped map, leaving the match
  and the bot's other queues alone.

Tests: `test_bg_bucket_policy.cpp` (the invitation shortfall, the cap-below-floor bucket, the margin trim, an invitation that cannot
be taken back, the drain rule), and `test_bg1_wiring.py` test 30 plus `test_fill_charge` with
`test_fill_waiting_mutation`, `test_fill_plan_waiting_mutation`, `test_fill_charge_mutation`, `test_fill_charge_rule_mutation`,
`test_fill_charge_held_mutation`, `test_fill_release_margin_mutation`, `test_map_drain_inside_mutation` and
`test_map_drain_rule_mutation`.

There was no live run in this round.

## R4: autonomous bot-only matches (issue #597, round 4)

`TortoiseBots.Bg.Autonomous` now seeds as well as permits. With it on and no real player waiting in a queue, the host runs a
seeder after the human fill (`SeedAutonomousQueues`, one bracket per map in `Bg.Maps`):

- **Bracket:** the bucket the module already holds bots in is kept fed first (a running match is topped up); otherwise the bracket
  with the most free, ungrouped bots wins, provided both sides can reach the module's per-side floor (`BgSideMin`). A bracket that
  cannot form that pair is left to the pool.
- **Target and pace:** free, ungrouped pool bots are queued through `WorldSession::JoinBattlegroundQueue` on both teams up to the
  same per-side target the human fill uses (`HumanBgSideTarget`, module minimum plus one), five a side per 5 s pass, under
  `Bg.AutonomousMaxInstances` (default 1, always clamped below `Bg.MaxInstancesWithBots` so the last slot stays with a human's
  fill) and `Bg.MaxBots`. The held count is queued + invited + inside, so a running match is not over-queued. A bucket with no
  running match must fit both teams' floor under what `Bg.MaxBots` leaves before one bot is queued, and pays that floor before
  the margin; waiting seeds are released when it no longer fits. A running match is topped up only into the physical room its own
  instance has per faction (`SeedRoomOf`: everyone inside and every invitation, humans included), never behind a full side. At
  the core's creation hook (`CanCreateBattleground` → `SeedCreateAllowed`) a queued seed opens a new bot-only match only while
  `Bg.AutonomousMaxInstances` still has room for one, so a budget lowered after the entries were queued does not start a second.
- **Predicate:** every candidate goes through `BgQueueRefusalOf`, so a commanded, grouped, already queued, inside, run-bound, in-LFG,
  deserter, out-of-bracket or capped bot is never picked. `BgQueueCaps.ownBucketRunning` lets a top-up of the bucket's own running
  match pass the instance cap: the core's free-slot fill takes the bot, so no new instance is created.
- **No-human accept and no orphan:** a track the seeder queued carries `autonomous`; while the switch is on,
  `BgHumanEntryInviteAnswer`'s `botOnlySeeded` argument lets it accept on its rolled delay without a human, and `TickBots` passes
  that flag as the bucket's demand so the orphan grace does not drop it. A bot that got a master meanwhile does not get the
  exception (`track.autonomous && S().autonomous && free`). A seeded entry with no invitation yet leaves the queue as soon as a
  real player waits anywhere (`BgSeededQueueYields`), so it cannot hold an instance slot for the queue timeout; an invited or
  inside bot stays.
- **Default stays off:** `TortoiseBots.Bg.Autonomous = 0`; the switch costs pool bots (a WSG match is twelve at the default minimum,
  AB another twelve, AV twenty-two) and is documented as such on the queue settings page. `FillHumanQueues` is independent: with
  the seeder on and a human waiting, the human fill still owns queueing.

Tests: `tools/test_autonomous_bg_seed_policy.cpp` (switch off/on, empty bracket to the per-side target, floor, top-up, a
single leaver replaced on its own side, caps and their exemptions, the seeder's own instance budget and the human slot it leaves,
the uninvited-entry yield, the combined floor against `Bg.MaxBots` with the floor paid before the margin, the live room a top-up is
bounded by, the creation budget, every candidate refusal — commanded, hired, queued, inside, run-bound, out-of-bracket, deserter —
and no-human accept); `forever/tools/test_bg_seeder_wiring.py` builds and runs it and pins the gate, both teams, the shared
candidate predicate, track flag and resets, default, the instance budget, the yield, the room read and the creation budget; the
`botOnlySeeded` cases live in `test_bg_join_leave_policy.cpp`. `test_bg1_wiring.py` pins the cap condition, the invite argument,
the release filter and the creation hook's seed check.

There was no live run in this round.

## R5: real players first in running battlegrounds (issue #17)

When `TortoiseBots.Bg.MakeRoomForPlayers` (default `1`) is on and an uninvited real player or human-led group queues for a map and
bracket whose running or waiting instances have no physical room left on their faction, `MakeRoomForPlayers` (`TbBgQueue.cpp`)
checks the pure rules in `ai/playerbot/policy/bg/BgMakeRoomPolicy.h`:

- Any instance that already has enough physical room wins with zero evictions (`BgSeatsToFree` returns `0`).
- Otherwise an instance with enough evictable free bots on that faction (preferring instances with more real players) frees
  `BgSeatsToFree` seats all-or-nothing (`BgPickVictims`): pending invitations not yet inside decline via `SendPort(false)` first,
  then inside bots leave via `LeaveBattleground(true, true)` (no Deserter), sorted by lowest score (`GetHonorableKills()` +
  objective stats `GetAttr(0..4)`), then most recent joiner. Flag carriers, bots in combat, bound bots and bots grouped with a
  human (checked via `GetOriginalGroup()` / non-BG `GetGroup()`) are never evicted.
- `ScheduleQueueUpdate` is scheduled for the bucket, and `FillHumanQueues` skips queuing a second instance for buckets
  accommodated in the existing match (including waiting briefly when bots exist on the team but are temporarily in combat or
  carrying a flag). Each swap logs one `TC_LOG_INFO` line and one `kind=leave why=make-room` event; `.tb bg status` prints
  `make_room=`.

Tests: `forever/tools/test_bg_make_room_policy.cpp` and `forever/tools/test_bg_make_room_wiring.py`.

## Open item: D4.2 short pool

D4.2 says offline in-bracket pool characters are logged in for a short pool. This round uses only bots the pool already has online:
the W0 pool is level 1, so a WSG 10-19 or AB 20-29 queue is never filled from the pool as shipped (L-Q uses the test kit's level 19/29
bots). Logging in a bracket-matching pool character on demand belongs to the pool scheduler (its login rate, accounts and target) and
is not part of BG1: **D4.2 is open, to be closed with the pool work behind BG3**.

## Risks

- The match's own minimum is the core's (1 per side on the pinned rows). The veto keeps a new instance from starting before the target
  is held, but once it starts the first invitations are the core's pick; the rest follow through the free-slot fill within a queue
  update (5 s at most).
- The W0 pool is level 1: a bracket with no levelled pool bot gets the 180 s line instead of bots.
- Arenas are out: an arena invite has no map in the data loader and a bot inside an arena is not managed.
