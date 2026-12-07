# TBF #159: the vanilla dungeon plans, re-anchored to this world (2026-11-23)

Branch `waterys/dungeon-plans-159` off `origin/dev` (09463517a). Zero core changes, zero module code changes: plan rows
(`forever/sql/world/2026_11_23_10` to `_26`), their spawn data (`forever/data/plans`), the generator and its test.

## 1. Why the rows had to change

The plan files are the agent's (`forever-agent/dungeons/<plan>.json`), written on Turtle WoW. `plan-export --forever`
turns them into this module's rows, but every unit row keeps its Turtle position, and `.tb plan check` matches unit rows
to the pinned world DB's creature spawns (TbPlanMatch.h: 5 yd matched, 15 yd near, one-to-one). On dev, the Deadmines rows
(`2026_11_20_11`, an export of forever-agent b7c87854) check offline as **161 matched, 15 near, 47 missing**. The misses:

* **patrols**: the Turtle patrol row stands at the first point of Turtle's path; this world's patroller has its own spawn
  point and path (`creature_addon.PathId`), often 5-20 yd away;
* **one patrol named by two pull groups**: both rows want the same spawn, so one of them is always missing;
* **Turtle-only creatures**: Defias Companion 3450 (in 8 Deadmines rows) has no spawn on map 36 here;
* **Turtle-only packs**: the Deadmines hall (leg 5) has three packs that are not in this world, at points the navmesh
  does not reach either.

The good news: this world's classic spawns are Turtle's spawns with 20000000 added to the id (spawn 79144 there is
20079144 here, same entry, same place), so nearly every pack member is still where the plan says.

## 2. What the generator does

`forever/tools/plan_rows_forever.py --sql <export> --out <file>` (the docstring has the rules) reads the exporter's
rows and the map's spawn list (`forever/data/plans/spawns-map<N>.tsv`, and the patrollers' waypoints in
`paths-map<N>.tsv`, both written from `TDB_full_world_forever_2026_10_14.sql`: the TDB this core names), then:

1. pack, boss and first rows take the nearest free spawn of their entry within 15 yd;
2. a patrol row that repeats an earlier step's patrol is dropped (the creature dies at the first step); the others take
   the free patroller whose spawn or waypoint path passes nearest (25 yd);
3. a pack row still unmatched takes the nearest free spawn within 30 yd (logged);
4. rows of entries with no spawn on the map are dropped and the entry leaves the step's `entries`; a boss step for a
   boss with no spawn is dropped too, unless the boss is an event boss of this world (Balnazzar 10813: Dathrohan turns
   into him);
5. a pull step left with no unit row is dropped and its leg renumbered, unless its pack is in this world and every
   spawn of it already is an earlier step's unit row (a re-pull of a cleared pack: the step stays);
6. per-plan fixes (section 3).

Every kept row is written at its spawn's exact position. The source text names the agent commit and the TDB.
`forever/tools/test_plan_rows_forever.py` re-runs the module's match against the committed spawn lists for every file
(every unit row must match, one-to-one), checks the text widths against the columns and the step numbering, and tests
the rules on a made-up map.

Export command (forever-agent dc169d89, built from source; the shipped bin/ is older and has no `--forever` check):
`forever-agent plan-export --forever --allow-draft --approach-hops --mmaps <test server mmaps> --out <dir>/ <plan>`.
`--skip-legs death_prophet_rakameg` (Razorfen Downs) and `--skip-legs duke_dreadmoore,scorn` (Scarlet Graveyard): legs
that only walk to a Turtle-only boss (Scorn is the Scourge invasion's, not a dungeon spawn).

## 3. Deadmines: the doors of this world

From the in-game checks on this world (client 70959 on the repack, sessions 17-18):

| object | in this world | plan |
|---|---|---|
| Heavy Door 17153 (factory) | opens on a click | `open` + `wait_object` (as exported) |
| Mast Room Door 16400 (after Sneed) | opens on a click; the core also links it to Sneed's death | **new `open` before the wait** |
| Foundry Door 16399 (after Gilnid) | opens on a click; lever 101834 next to it opens nothing | **new `open` before the wait** |
| Iron Clad Door 16397 | blown open by the Defias Cannon 16398 (needs Defias Gunpowder 5397, from the chest 17155) | `loot` 17155, `open` 16398, `wait_object` 16397 active_alt (as exported) |
| Heavy Door 17154 (west area) | not checked in game | `open` + `wait_object` (as exported) |

An `open` on a door that is already open does nothing (`TbRunTasksPure.h` `AlreadyUsed`: "already open: not used
again"), so the new rows are safe when Sneed's or Gilnid's death opened the door first.

### Gnomeregan: the leg 3 wall (pull groups 7-13)

Live runs on 2026-12-03 and 2026-12-04 chained the seven pulls of the descent from the z -291 tier to the z -318 tier:
the packs stand 17-35 yd apart (pull groups 10-12 are 16.7 and 17.4 yd apart), the party arrives with the healer at
2-15 % mana, a death or two per pull turns into a full wipe and the run's steps 151-157 cost 6+ deaths. The fix is in the
generator (`fix_gnomeregan`), not in the rows: a `rest` row before the first pull with `kPlanFlagRestFull` (1048576),
which holds the rest gate to 95 % health and 95 % mana for every member (its 60 s cap bounds it) instead of the ordinary
90/80/60 end lines — the 2026-12-04 run rested one second on the row without the flag because the party stood above
those lines; and, for each of the seven pulls, a `move` row at a back-off stand right before the pull with
`kPlanFlagStandPull` (8192) on the pull, so the party waits on the cleared ramp above its pack and the pack walks up to
it. Each stand is 18-27 yd from its pack's nearest spawn and at least 37 yd from the pack not cleared yet; the points are
on map 90's mesh (floor z read from the server's own mmaps, a complete walk between consecutive stands).

Three more rows fix the joins the 2026-12-04 run saw. Pull group 8's radius is 10 yd instead of the 14.3 yd the
re-anchor grew: the Mobile Alert System 7849 that spawns 10.7 yd from the row's centre (guid 20030144) counted as a
pack member and joined its fight. That spawn's loop runs 177 yd from the spawn to its far point and back, and its lane
passes 24.2 yd from pull group 8's stand and 16.1 yd from pull group 9's, so a `move` + stand-pull `pull` pair right
before the rest-to-full row and pull group 7's stand pulls it alone first, at its own waypoint 5 (-828.690 489.572
-303.937, 98.3 yd from the nearest wall pack, 99.0 and 97.6 yd from the units of pull groups 7 and 8). It goes before
group 7's stand, not group 8's: pulled later it joined pull group 7's fight (try 1) or pull group 8's (try 2) in the
2026-12-04 live runs. It also goes before the rest row, not after it: the rest is what group 7 opens the wall on, and a
7849 fight after it spent the party's health and mana again (the rest row happens where the patrol died). The pull's 70 yd radius keeps the whole loop inside the step's patroller listing (radius + 30 =
100 yd, the farthest point 98.6 yd), so the stand-pull gate always sees the patrol and waits for it; a patrol that misses one loop is
fetched by the straggler pull. The row's unit row is the spawn the row owns: another 7849 spawn's loop is also
inside that range (20030141's path reaches about 71 yd from the stand), and the run binds the row to 20030144's
spawn rather than to the entry, so a live 20030141 never holds or is fetched by it. The other wall patrol (guid
20030143, its path 800301430) stays 109 yd from that stand, outside the gate's clearance. A `wait_clear` row right after pull group 10, at that pack's own centre with 12 yd, holds
the party on the cleared ground until the 6232 there is dead: pull group 11's stand stands 10.9 yd from its spawn, and
the 6232 joined pull group 11 as a second pack. The row guards the 6232's own spawn: a 6232 left alive there out of
combat (the 2026-12-04 run advanced at the timeout and opened group 11 beside it) pauses the row with its entry
instead of letting the party walk on. Pull group 11's own pack is 16.5 yd from the wait's point, outside its
radius. Dark Iron Land Mine 8035 has no spawn row on map 90 in the pinned TDB because the wall's Dark Iron Agent 6212
summons it in combat: its SmartAI casts spell 11802 (Dark Iron Land Mine) on itself every 20-24 s (`smart_scripts`
entry 6212, id 1, target self), and the spell summons 8035 at the agent's feet for 1 min. No row can pull or wait for
it; the pull of the 6212 brings it and the party fights it at the stand.

Pull group 9's stand (#919, the 2026-12-06 live check of #881: the run stopped at step 159 in both tries, three death
rounds, the deaths 100 yd and more from the stand) moved from -774.0 572.0 to -775.8 578.0 -290.43. At the old stand the
pack's nearest Dark Iron Agent stood 23.0 yd away and the agent of waypoint path 800303410 passed 23.3 yd away at the
nearest point of its loop, 12.8 yd below the stand's floor (z -303.8) and 247 yd away by the mesh (the lower chamber under the
ramp has no short way up, and neither has the east corridor's patrol 20030132 at 31.7 yd): a unit the party sees from the
stand but can only meet after a walk through the wall's front. The new stand is the ramp's west edge, 17.6 yd from the
pack's nearest agent and 23.9 yd from the lower loop, so the pack is the nearest 6212 by 6.3 yd; it is on the pack's
floor (mesh z -290.43 against -290.98), one straight walk from pull group 8's stand (42.6 yd) and to the pack (17.5 yd), and
29.2 yd from pull group 10's stand (`forever path-check`, map 90). Dark Iron Land Mine 8035 stays unrowed (summoned in
combat); the plan test checks that no row names it.

## 4. The plans

### Current event replacements (December 5)

These counts supersede the November export counts below for these nine plans. The
historical match/navmesh results do **not** certify the changed routes.

| plan | replacement | legs | steps | units |
|---|---|---|---|---|
| scholomance | `2026_12_03_90` | 11 | 639 | 353 |
| stratholme_live | `2026_12_03_91` | 3 | 185 | 208 |
| dire_maul_east | `2026_12_03_92` + `2026_12_06_00` live fix + `2026_12_06_01` camp fix | 4 | 366 | 282 |
| dire_maul_west | `2026_12_03_93` | 6 | 439 | 249 |
| stratholme_undead | `2026_12_03_94` | 6 | 209 | 299 |
| sunken_temple | `2026_12_03_95` | 8 | 4328 | 342 |
| blackrock_depths | `2026_12_03_96` | 10 | 928 | 937 |
| lower_blackrock_spire | `2026_12_03_97` | 8 | 438 | 358 |
| maraudon_orange | `2026_12_03_98` | 7 | 843 | 349 |

Dire Maul East's `2026_12_06_00` migration is rows-only (the `2026_12_03_92` bytes stay): the spawn-point group is
pulled in parts from the start stand, the treant/crusher and satyr packs get a stand out of the next live pack's reach,
and 40 route points plus 5 pull stands leave no move-to-move hop over 60 yd (issue #920's live run).

Its round 2, `2026_12_06_01` (issue #931, the 2026-12-06 level-57 runs: wipes at run steps 2, 17, 162 and 196), replaces the same
rows again (366 steps, 91 pulls, 282 units; the run's step number is the step index across the legs, leg 1 starts at 182):
the opening (steps 2-12, rebuilt after the dme-4/dme-5/dme-7 runs) is one pack per fight from a new stand at -176 -337 (5 yd off a walked
point, no navmesh data in the repo; 27-29 yd from both patrol loops 803009440/803009470): the stomper 11465 (stand pull 8192, param 60),
then the tangler 11464 + two treants 11462 (stand pull; they join any pull of it, entries `11464,11462`; the treants' own later
pull is gone, same units), the phase lasher 13196 and the whip lashers 3/2/2; the second tangler + treants pack (old group 3,
patrol 803009430) is pulled as a stand pull from -132 -201 before the phase lasher, not after the crusher. The pinned spawn file
holds one tangler and two treants at the opening and the live instance more (dme-5: two 11464, three 11462), so the live list
is still owed.
The dme-7 run (fix/931 71f7b7ad9) added: the phase lasher and the whip lashers are pulled before the stomper (they stood 20-22 yd
from its in-shot loop node and joined it); the live-only static camp 4290361/4290349/4290350 at -159.1 -285.8 (on both loops and
19 yd from the walk north) is its own pull after the stomper, from a stand at -172 -310; the lone tangler 4290359 at -36.2 -205.0 is
pulled with pull group 4's phase lasher; and the two tangler stand-pull rows (the opening one and group 3) have their centre on
their own loop (nodes 6 and 12), within 55 yd of the stand, because the run reads a row's point only within 60 yd of the lead bot
(they were 80.2 and 73.4 yd, so the rows walked off their stands). The dme-8 run (12-08) stalled twice on the camp's stand -172 -310,
8.6 yd off the navmesh: the camp is now pulled after the tangler formation (both loops dead) from -166.133 -312 on the walk lane
(path-checked from the opening stand). `spawns-map429.tsv` carries every live-only Dire Maul East creature exactly as the test
servers' world DB stores it (4290355-4290358 and 4290360 exist on none); a plan test checks that every guid a row names is a spawn
of the file with a unit row of that row on it. Still unowned by any row: the tangler camps 4290353/54/63 (-96.5 -347.6, 5.6 yd
from the seq 50 stand) and 4290351/52/62 (-34.0 -368.2), the phase lasher 4290846 (-51.4 -358.1), the whip lashers
4290610-4290613 and 4290618 (near seq 66-68), the satyr 4290254 (11451) and the lower-floor satyrs 4290262, 4290269 and 4290273. `kill_first` is `11462,11464,...`
(the melee treants first on the tank, then the caster, so the party is not split); on the strip at y -200 the walk east no
longer passes the stomper 11465 (a patrol), phase lasher 13196 and crusher 13021 unpulled (14 deaths at steps 17-20): the
whip lashers, stomper, the second tangler + treants pack, phase lasher and crusher are each pulled alone, west to east, from
a stand 20-25 yd off and 30+ yd from the next live pack; the leg-0 satyr camp
11454/11455/11456 (pull group 49, three bodies within 5 yd of each other, so one pull) is pulled from a stand 23 yd off;
and leg 1's walk west along y -398 no longer meets three unpulled camps (the 11452/11453/13276/11457 camp at -22..-33 that
killed the party at step 196, the 11456 ambusher and the 11452/11453 camp at -79..-95): each is pulled once, east to west,
right after the point that reaches it (the camps at -22..-33 and -79..-95 from stands 24 yd east of them), and the duplicate
rows at the end of the leg are gone. Leg 0's pull group 44 (11452/11453 at -80..-93 -464) is pulled from a stand 22.4 yd off
at -115.0 -458.5 (it was pulled at 0 yd; its rogues are the likely source of the stray 11452 at step 162).

Dire Maul West's `2026_12_09_00` migration (issue #1005, the first live run, a level-60 party of five on forever-test4) rewrites leg 0
and moves 15 points of the other legs. The plan's first point (-91.25 208.19) is the spawn and corner node of Ironbark Protector 20300036;
the world DB (and the pinned `spawns-map429.tsv` / `paths-map429.tsv`) has eight Protectors 11459 (elite, level 57-59, health
4 234 x 6 at level 59, melee 361-467 every 2 s, Trample, Knock Away and a third spell), all on waypoint paths, none in a formation, no
script that wakes the treants (the treant and guardian groups, 11458/14303, link only to each other). The outer ring (20300036 SW,
20084243 NW, 20300038 NE, 20300037 SE; counter-clockwise, x -92..120, y 208..344, 689 yd, about 248 s a lap at walk speed 2.78 yd/s) and
the inner ring (20300040 SE, 20300039 NE, 20084244 NW, 20300041 SW; clockwise, x -83..113, y 221..331, 610 yd, 220 s) lie 13 yd apart,
so a party in the courtyard is inside the aggro ring of several at once; the run met two at arrival (11 895 and 13 820 health left)
and wiped. Leg 0 now opens on an arrival stand in the south corridor (-74 184 -3.43; on the navmesh, 25.8 yd by path from the entrance
trigger point; 24.2 yd from the outer south lane, 37 yd from the inner one, 50 yd from the treants), pulls the four outer Protectors
one at a time from it (stand pull 8192, clearance 30 yd, one patrol unit row on each spawn, a full rest before each stand), then the
four inner Protectors from a stand at -60 196 (25 yd from the inner south lane; it is 12 yd from the outer lane, so the outer ring
dies first), and only then the treants (old pull group 2). The old pulls at the corners (pull groups 0, 1, 10, 11, 31-34) are gone, with
three path rows where they stood. A level-60 party of five is expected to beat one Protector at a time (about 25 000 health against the
damage dealers' 20-25 s; the tank's 8.4 k health against 200-450 damage a second before the healer), not two or more together; if
the tank dies in a lone fight the party's gear, not the plan, is what to raise. Every plan point (439) was read against the v16 tiles
of map 429 (nearest walkable point) and every hop between consecutive points is a complete path; the 15 points 0.4-1.5 yd off the floor or
the mesh are snapped. `test_plan_rows_forever.py` (`dire_maul_west protectors`) checks the stands' distances to every live lane, the
order, the rests, the unit rows, the snapped points and the idempotent replay.

The second live run (dmw-2, level 60, 100 minutes, step 288 of 457, no counted wipe, two pauses) showed what the plan alone cannot
carry. (1) A Protector's Knock Away throws a bot into the air and the host's flight watcher (`TbThrown.cpp`, `thrown: ... landed at z`)
lets it land where the spline ended: the tank hung at z 5.03 over a floor of -3.4 for 8 minutes (59 samples on one point; the mage
hung 4.4 over the open stand for about 17 s, the hunter at 5.03 too), no navmesh polygon under it, so the walk to the stand was
`stall:partial` twice (my probe: both directions `partial`, 8.7 yd off the mesh), the Protector never lost health (100 % at the fight end,
row 7; it could not reach a bot in the air) and the run skipped the row. The skipped Protector then walked its lane 12 yd from the second stand and joined the inner pulls
(row 16: Protector and treants, party min 31 %, skipped again): `test_plan_rows_forever.py` now runs `plan_clearance` on the rewritten
part, and with row 7's Protector left alive it reports exactly that (lane 803000380 12.6 yd from the second stand). (2) The stand-pull
gate never reads a patrol's lap for a non-boss unit (`FillStandPullUnits` leaves `cycleMs` at 0), so a row waits the 90 s default (two
loops, 180 s, behind another patrol) while the outer lap is 248 s and the inner 220 s: rows 1 and 4 fell back to a plain pull (the tank
walked up to the Protector at its lane, 73.5 yd from the stand in row 4). Both are run and host matters, not plan data. The later stops
are plan order: step 99 pulls four of the eight pylon guardians (11483) with the other four (11480, one 15 yd off its approach
point) in reach, so the priest died to an Arcane Aberration; the path rows of leg 2 (seq 39-44, global 187) walk through two living
5-unit packs (owned by seq 49 and seq 121) and 5 lanes, and three bots died there to Eldreth Seether and Illyanna Ravenoak. Round 4 takes those two plan parts. Step 99 is now six stand pulls from
the open plateau north of the pylon room (121-131, 444-465, z 28.8, all on the mesh): a pair on the north side from 131 465, then one
guardian each from 131 462, 126 455 and 126 450, the west pair from 121 445 and the last one from 121 444, every stand 24-28 yd from its own
units and 24 yd or more from every other living guardian, with a full rest row before each; the 'clear the remaining guardians' row and the
pylon hold stay as fallbacks. The two lower packs (old steps 112 and 113) are pulled before the walk up to the plateau, which ran 0.4-12 yd past
them. Leg 2 (global step 187) pulls the pack at 61 529 from a stand at 90 531, the five-unit pack at -20 528 from 10 528 and the pack at
-64 527 from -36 527 before the walk west; the old rows that owned them stay as catch-alls. `plan_clearance` now runs over all six legs
(`dmw_clearance_errors`): 468 findings before, 510 after (the pack findings fell from 128 to 90; the 420 lane findings are higher because the new
stand and walk rows lie in the same Eldreth Spectre lanes that cross the whole pylon room and corridors). Nothing is left unpinned: 476 distinct pins
in `data/plans/dire-maul-west-clearance-pins.tsv` (386 lanes, 90 packs that a later row owns or that nothing owns, the arcane 14400), each with a
floor and a reason, a stale pin fails the test. The lane pins in the pylon room and the corridors are unavoidable (the lanes cover the floor and
the Spectres are pulled by their owner rows); the rest are deferred ratchets on the Turtle-export route, not clearances. Not verified without a
live run: line of sight and the guardians' assist radius from the new stands, and the host's behaviour with the repeated stands. The Protector rows' timeout_s is set from the lap: 310 s on the four outer rows (lap 248 s, 1.2 laps + 10 s), 280 s on the inner four (lap 220 s), and the
test holds every row to 1.2 laps + 10 s until the run reads the lap itself (#1028). The inner stand (-60 196) lies 12 yd from the outer ring's south lane,
and no stand does better: the inner south lane is 25 yd from it, so a stand 22 yd from the outer lane (y 186 or less) is 31 yd or more from the inner
lane, past the 28.5 yd shot, and the courtyard inside the inner ring drops into a pit (floor -6.8 to -8.3 against -4.8) that leaves only x -65 or less
at 18 yd from the inner west lane. So the order (outer ring dead first, enforced by the test) is the only plan-side guard; a stalled outer row ends
'skipped, not cleared' and the inner stand then lies in that Protector's reach (it passes the stand about 10 s of its 248 s lap). A plan row cannot make
the inner stand wait for it: a pause on a live patroller needs a run change (a stalled stand-pull row that pauses instead of skipping, like a boss row).

All nine regenerate byte-for-byte on dev after #840's repull-preservation change.
Migrations 90–98 were already applied in the [PR test run](https://github.com/TortoiseBots/TortoiseBotsForever/pull/864#issuecomment-7434046889),
so their bytes, including headers, remain unchanged. The additive migration
`2026_12_05_90_tortoisebots_high_plan_needs.sql` clears inherited item requirements
for the five high-dungeon replacements, which define none; 95–98 already clear
`ai_dungeon_leg_need` and name `low_plan_events.py` correctly in their headers.

Sunken Temple's 2,348 → 4,328 steps are intentional: **1,979 retrace moves and
one barrier check**, with no duplicated combat or companion rows. See the
[route accounting and limits](low-plan-events.md#sunken-temple-route-accounting).
The test run loaded all nine plans but did not reach their new event sequences;
end-to-end completion, reverse-path walkability and recovery remain unproven.

### Historical November export evidence

The following table and not-exported list describe the original November snapshot,
not the current availability or counts of the replacement plans above.

Offline `.tb plan check` = the module's match run on the committed spawn list (my copy reproduces the live numbers of
Ragefire Chasm, 95 matched 1 near 7 optional, and Wailing Caverns, 193 matched). Navmesh = forever-agent
`plan-check --forever` on the test server's mmaps (the plan file's own points, before the drops; "detour" findings are
warnings about long ways round to a pull spot, not failures).

| plan | file | legs | steps | units | check (matched / near / missing) | dropped rows / pull steps / boss steps | navmesh |
|---|---|---|---|---|---|---|---|
| deadmines | `2026_11_23_10` | 15 | 184 | 171 | 170 / 1 / 0 | 60 / 4 / 0 | 6 of 205 points fail (1 root) - the 3 dropped hall pulls |
| blackfathom_deeps | `2026_11_23_11` | 7 | 322 | 205 | 202 / 3 / 0 | 27 / 9 / 1 | 43 of 244 points fail (2 root, 41 re-anchored after an earlier failure) |
| blackrock_depths | `2026_11_23_12` | 10 | 909 | 935 | 935 / 0 / 0 | 5 / 0 / 0 | 39 of 1000 points fail (1 root, 38 re-anchored after an earlier failure) |
| dire_maul_east | `2026_11_23_13` | 4 | 306 | 278 | 273 / 5 / 0 | 56 / 1 / 0 | ok, 275 points on the map 429 navmesh |
| dire_maul_north | `2026_11_23_14` | 5 | 151 | 244 | 239 / 5 / 0 | 29 / 0 / 0 | ok, 243 points on the map 429 navmesh |
| gnomeregan | `2026_11_23_15` | 5 | 176 | 165 | 165 / 0 / 0 | 3 / 3 / 0 | 1 of 186 points fail (0 root, 1 re-anchored after an earlier failure); the patrol row's two points are waypoint 5 of the patrol's own path and were not re-run through the navmesh check |
| lower_blackrock_spire | `2026_11_23_16` | 7 | 437 | 358 | 357 / 1 / 0 | 55 / 1 / 0 | 10 of 385 points fail (1 root, 9 re-anchored after an earlier failure) |
| maraudon_orange | `2026_11_23_17` | 6 | 781 | 348 | 348 / 0 / 0 | 79 / 0 / 0 | 1 of 349 points fail (1 root, 0 re-anchored after an earlier failure) |
| maraudon_purple | `2026_11_23_18` | 6 | 1498 | 395 | 395 / 0 / 0 | 95 / 2 / 0 | 1 of 401 points fail (1 root, 0 re-anchored after an earlier failure) |
| razorfen_downs | `2026_11_23_19` | 3 | 488 | 209 | 208 / 1 / 0 | 24 / 1 / 0 | 38 of 264 points fail (2 root, 36 re-anchored after an earlier failure) |
| razorfen_kraul | `2026_11_23_20` | 9 | 452 | 177 | 177 / 0 / 0 | 18 / 8 / 1 | 64 of 287 points fail (1 root, 63 re-anchored after an earlier failure) |
| scarlet_armory | `2026_11_23_21` | 2 | 75 | 74 | 73 / 1 / 0 | 18 / 7 / 1 | 14 of 84 points fail (1 root, 13 re-anchored after an earlier failure) |
| scarlet_graveyard | `2026_11_23_22` | 3 | 80 | 93 | 93 / 0 / 0 | 15 / 6 / 0 | 20 of 119 points fail (1 root, 19 re-anchored after an earlier failure) |
| scarlet_library | `2026_11_23_23` | 3 | 83 | 77 | 77 / 0 / 0 | 8 / 2 / 1 | 4 of 84 points fail (1 root, 3 re-anchored after an earlier failure) |
| scholomance | `2026_11_23_24` | 10 | 638 | 353 | 353 / 0 / 0 | 101 / 33 / 0 | 3 of 524 points fail (1 root, 2 re-anchored after an earlier failure) |
| stormwind_stockade | `2026_11_23_25` | 5 | 96 | 90 | 90 / 0 / 0 | 0 / 0 / 0 | ok, 87 points on the map 34 navmesh |
| stratholme_live | `2026_11_23_26` | 3 | 184 | 208 | 208 / 0 / 0 | 23 / 2 / 0 | ok, 231 points on the map 329 navmesh |

What the navmesh failures are, after the drops: the off-mesh points of Deadmines (hall), Razorfen Downs (the Rakameg
leg), Scarlet Armory, Graveyard and Library were all in packs or legs that are not in this world, and none of those
points is in the files any more (checked by grep). What stays: Blackfathom Deeps' first point (-323.9 193.8 -64.7) is in
the entrance water and the mesh has no dry way to it (partial path, 10.7 yd short), so that plan needs a mapping walk
before a live run; every other root failure is a "detour" (a pull spot 28-44 yd away whose walked way is 90-450 yd: the
tank finds no firing spot within range), which the run leader's approach-stand search handles but which only a live
walk proves. **At the November snapshot, no plan except Deadmines had had a live run** (section 5).

Blackfathom Deeps was regenerated after a live run with an entry walk: leg 0 now opens at the instance entrance and the world mesh's own 401.5 yd route (26 move rows, every hop a complete path-check on map 48) ends at the pool edge, where the plan's original pool point follows as a 4 yd swim. The walk's one route in runs past the packs leg 2 pulls, so seven of leg 2's pull groups (0, 5, 6, 40, 41, 43 and 44: the packs of 4815, 4818 and 4821, whose unit rows stand 1.3-12.4 yd off a walk point) are pulled on the way in: each pack's own pull row keeps its stand, radius and entries and moves to just before the walk point nearest it, with its unit rows (leg 2's rows stay and find their units gone). That file is 355 steps, 205 unit rows; the 322 in the table above is the 2026-11-23 export.

Blackfathom Deeps' deep-water flag (TBF #970): dev's plan carried no row with the swim flag 524288, so the forever-agent export's swim rows (a different route: 5 legs, 385 steps, 126 flagged rows, with no Sarevess or Velthelaxx leg and no entry walk) never reached it. `2026_12_07_00_tortoisebots_plan_blackfathom_deeps_swim_rows.sql` is a rows-only migration that ORs the flag into the 40 dev rows the export's wet rows cover (same spot, or within 3 yd of a wet point or wet hop and nearer to it than to a dry export row): leg 0 the entrance pool and the Ghamoo-ra basin (28), leg 2 (6), leg 4 (6); an export row at the identical spot decides, so leg 2 seq 101 (a dry export row stands there) is left unflagged. The plan file 2026_12_04_00 stays as the generator wrote it. The export's other wet rows are chain points on its own route; dev's route reaches the Kelris area on a dry ledge (leg 5, z about -25), so the export's far wet approach point (-796.3 -123.2) has no dev row. The flag only acts with `AiPlayerbot.DungeonRunSwim = 1` (default 0, `forever/conf/aiplayerbot.conf.dist` line 234); the leg 4 boss row's flag was inert until TBF #975 (the swim walk took move and pull steps only; a swim-flagged wet boss row is now swum to, past one move's reach too, once the navmesh hops stall: in too-far legs (a straight leg over the water first, then the path leg, then the plan's earlier dry points), falling back to the stand search if the swim is refused or stuck). Regenerating the 2026_12_04_00 plan file would drop these flags: re-run the swim migration's matching against the new rows, or keep the migration applied after it.

Blackfathom Deeps' Old Serra'kis (TBF #975, the survey bfd-diag-300c): the boss stands in 18.8 yd of water (no dry or shallow stand within 40 yd), and the plan reached his row from step 299 in the north pool, whose water ends at y -100 behind a solid band; a second band (y -125 to -140) separates the middle pool from him, so no straight swim or navmesh hop worked and every live run paused 'not reachable from this floor'. `2026_12_08_00_tortoisebots_plan_blackfathom_deeps_serrakis_swim_route.sql` inserts, as leg 4 seq 35..52 (steps 300..317), three dry ledge rows back to the middle pool (the plan's own rows of leg 4 seq 6, 5 and 4 in reverse) and the surveyed open-water route (14 points plus one added half-way point, every hop at most 16 yd, all moves with the swim flag 524288, z -33 except the two points of the ridge opening at z -36), and moves the boss row and its unit rows to seq 53 (step 318 of 373). The run must reach the ledge rows with leg 4's packs of seq 2 and 3 cleared (steps 267 and 268); the rows after the boss are unchanged (no return rows are added: the walk to leg 5's first row is the plan's own). The run's executor lifts every swum goal to the water surface, so the two points at z -36 (a ridge opening passable only deep) are swum at the surface level too.

Not exported (the exporter refuses rows this module has no format for; nothing written):

| plan | why |
|---|---|
| dire_maul_west | 5 `hold` rows (Tendris, Illyanna, Immol'thar) |
| scarlet_cathedral | a `hold` at Mograine |
| shadowfang_keep | a `gossip` step (the courtyard door) |
| stratholme_undead | a `hold` at Baron Rivendare |
| sunken_temple | a `wait_for` on units and a `hold` at Atal'alarion |
| uldaman | `use_item`, a boss `loot_item`, a `ritual` (the Keepers' altar), `hold` |
| zulfarrak | an `area_trigger` step, `wait_for` on units, `leftover_entries` |
| upper_blackrock_spire | a raid plan (kind `raid`): the rows are a dungeon plan |

Turtle-only maps (no spawn in this world, not exported): crescent_grove, dragonmaw_retreat, emerald_sanctum,
frostmane_hollow, gilneas_city, hateforge_quarry, karazhan_crypt, lower_karazhan_halls, upper_karazhan_halls,
stormwind_vault, stormwrought_ruins, timbermaw_hold, windhorn_canyon; black_morass is the Burning Crusade's map 269.
Raids (molten_core, onyxias_lair, blackwing_lair, zul_gurub, ruins/temple of Ahn'Qiraj, naxxramas) are not in this ticket.

## 5. Live

**Deadmines: live-proven to the last boss (2026-11-23, Waterys Island Test server, Audrey's OK).**

Server: core b441bf74 (dev's pin), module = local test branch `test/159-live` (this branch + the open talent PRs #235/#249,
never pushed; the trait-tree talent builds are only there), the plan rows applied by hand (`forever/sql/README.md`), boot:
`Loaded 19 dungeon plans ... 0 rows refused`, `Loaded 4675 dungeon step units for 19 plans (0 rows refused)`.

Party: level 22, the `rfc/kits-level22.csv` gear (protection warrior with the new shield, section 6), `.tb spec` + `.tb
talents` (#235 builds: 13 points each), one bot per account, a GM commander bot (`.tb master party Dmtank Dmcmd`), roles set.
`.tb plan deadmines check Dmtank`: **units=171 matched=170 near=1 missing=0 steps=128 steps_ok=128 steps_short=0** (the
offline numbers).

| segment | time | steps | result |
|---|---|---|---|
| run 1 (`.tb run start Dmtank deadmines`) | 17:51-18:25 | 0-84 | Rhahk'Zor and Sneed's Shredder dead, 61 pulls, 9 deaths, 1 wipe (step 29, a Defias Evoker pull; the run revived itself). Paused at step 84: "no walkable path toward -186.0 -533.0 51.3": two `pull group N approach` moves of the dropped hall packs were left in the rows. **Fixed** in the generator (an approach move goes with its pull group) and the test; the rows reloaded with `.tb plan reload` (no restart) |
| run 2 (`from leg gilnid`) | 18:27-18:50 | 84-126 | Gilnid dead; 8 deaths, 1 wipe (step 101, Goblin Engineers). Paused at step 126 (`wait_clear` after the gunpowder: "waited 90 s; 1 hostiles still near the spot"); one `.tb run resume`: "no hostile within 45 yd" |
| run 2 after the resume | 18:51-19:21 | 126-184 | cannon used, the Iron Clad Door `active_alt`; Mr. Smite, Captain Greenskin and **Edwin VanCleef dead**: `state=done note=plan done (1 wipe, 2 near wipes, 3 lead deaths)` |

Doors, as planned: Heavy Door 17153 and 17154 `open ... done: opened`; Mast Room Door 16400 and Foundry Door 16399 `open ...
done: already open (state 0): not used again` (the boss's death had opened them; the new rows are harmless); the gunpowder
`loot ... done: 5397:1`, the cannon `open ... used`, `object ... 16397:active_alt`.

Totals: about 87 minutes of run time, 22 deaths, 2 wipes, 2 pauses (one plan bug, fixed; one `wait_clear` timeout). Level 22
was enough; no level-24 retry was needed. Setup findings (test-server only, no code change): `.tb create` takes only accounts
named in `TortoiseBots.Create.TestAccounts` (added for TBRAID20-25); talents auto-spend into the default tree on `.tb level`,
so `.tb spec` must come first (or `reset talents` + `.tb talents`); the kits' priest/mage daggers and rogue crossbow need the
weapon skill (`.tb learn` 1180 / 5011); a masterless tank has no engine (`.tb master party` first); loot filled the tank's
bags below the 12 free slots a run start needs (two bags each).

**Zul'Farrak: first live run (2026-12-06, a test server, TBF #928).** 90 minutes from step 0 to step 177 of 312 (83 pulls
planned, 47 done): it stopped three times in leg 9 and once in leg 11, all plan rows. Leg 9's 27 opening rows ran a route
over ground with no navmesh (`no walkable path toward 1718.4 1431.2`, then `unreachable` on every hop); the way back from the
north pulls crossed the pool (`crosses or ends in liquid`); the gong row asked for the Mallet of Zul'Farrak (item 9240),
which this world does not have (`no bot of the party carries item 9240`, `.tb additem` stores nothing). Leg 11's first chest
stand was 3.55 yd from the chest and the lead bot stopped 3.5 yd short of it (`too-far`, reach 5 yd); the other 30
chest stands of leg 11 sat 3.0-3.6 yd from their chests. Fixed by
`2026_12_06_00_tortoisebots_plan_zulfarrak_leg9_fix.sql` (leg 9 renumbered 0..13: starts at the leg 8 end, dry east-bank
way back, no `use_on`; the boss row waits for Gahz'rilla at his spot and the run goes on; all 31 chest stands 1.5 yd from their chests),
pinned by `test_zulfarrak_leg9_and_chest_fix` in `forever/tools/test_plan_rows_forever.py`. Gahz'rilla himself cannot be
summoned in this world until ForeverCore has the Mallet. Still open: ten other plan moves more than 60 yd from the move
before them (loader warning).

**Zul'Farrak: third live run (2026-12-06, TBF #953).** The stairs paused twice. Leg 12 seq 11 walked to (1889.094 1244.127 28.903),
4.73 yd above the stairs' floor at that x and y (z 24.18; the z 28.9 floor is 4.8 yd further up the ramp): `off-mesh`. It is now
(1888.750 1248.970 28.900), 0.01 yd off the mesh with a complete route in and out. The hold at leg 12 seq 17 read the pyramid
event's data 1 for exactly 3 (wave 1); a wipe in wave 3 (data 7) sent the run back to it and it waited its 90 s for a value the script
never writes again (`event not done after 90 s (18 of 18 down)`). The script only raises that data, so the holds at leg 12 seq 17
and leg 13 seq 0 carry the new flag 2097152 (done at the value or more); leg 15's hold (8, the last phase) stays exact. Fixed by
`2026_12_06_02_tortoisebots_plan_zulfarrak_stairs_fix.sql`. Every move row of the plan is listed with its distance to the mesh in
`forever/data/zulfarrak-mesh-points.tsv` (probed offline on map 209's tiles, none over 3 yd) and `test_zulfarrak_stairs_fix` holds
the plan to it.

**Zul'Farrak: fourth and fifth live runs (2026-12-07, TBF #977).** The whole party died in wave 1 of the pyramid event at step 257
(leg 13 seq 0), in both runs. The hold stood on the landing (1887 1274 42) with radius 30. The script (classic_instance_zulfarrak)
sends the wave up the ramp to the landing in groups of 2, 3, 4 ... every 10 s, and a hold pulls any awake unit of its row inside its
radius that has not come within 10 s, so the tank and the party were walked down the 16 yd wide ramp into the stream, away from Bly's
crew (the freed crew stands at 1883-1891 1263-1273): five deaths with the killers at z 22-41, y 1243-1263, 12 awake and 8 of 20 down
60 s into the wave. Both holds (leg 12 seq 17 and leg 13 seq 0) now stand on the dais' foot at (1887 1284 43.7), on the navmesh, 10 yd
behind the arrival points and behind the crew, with radius 14: the circle ends at the landing (y 1270), so no unit on the ramp is read
or pulled. `2026_12_07_01_tortoisebots_plan_zulfarrak_stairs_event.sql`; `test_zulfarrak_stairs_event` holds the rows to it and
`forever/data/zulfarrak-mesh-points.tsv` lists the spot. The 6.7 minute `holding the spot` of zf-4 after the wipe: the hold ends on data 1 reading 7, the script raises it only when every unit of the wave is dead, and a hold read only the units inside its radius, so a unit that went home to the foot of the stairs (the killers 7789 and 7788 were not among the four kills after the revive) kept the wave open while nothing was in sight. The run leader now reads a phase-counter data hold with unit entries (flag 2097152) out to 30 yd, idle-pulls only inside the radius, and pulls a unit beyond it once the data has stood still for 120 s (`HoldSweeps`, `kHoldSweepMs`; the clock starts again when the data rises), The hold's guard picks up a mob on a party bot only within radius + 4 yd of the spot (radius + 6 yd less the 2 yd it keeps inside the fight leash's edge; live since #979 set `distSpot` on the party's attackers). Later rounds: a fight or a unit new to the read starts the sweep clock again (the sweep never meets a wave still coming), the sweep is a ranged pull from the spot first and a walk only after a second 120 s, and a fight leash keeps the tank within radius + 6 yd (see the zf-9 paragraph). Leg 12 seq 17 and leg 13 seq 0 time out after 240 s and 600 s, past the sweep. Open until a live run shows whether wave 1 is survivable now.

**Zul'Farrak: sixth live run (zf-6, 2026-12-07, TBF #977).** With the dais hold the party stood still for 2 min 25 s with no death and
killed 11 of wave 1's 23 units. The 120 s sweep then fired (the data had stood at 3 since the hold began; the fights did not restart
its clock) on a unit down the ramp, the tank walked to the ramp head (1886 1261, z 40, 23 yd off the dais), and after the fight the run
rested there: the hold's walk back runs only after the post-fight rest. The ranged followed the tank, the next groups of the wave
came up the ramp onto a party resting off the dais, and five bots died at y 1254-1269, two of them at z 36-38 on the ramp. Now the sweep clock starts
again with every fight, the sweep reaches only 8 yd beyond the radius (the landing, not the ramp), and a hold whose tank is more than 8 yd off the
spot walks back before it rests (the rest is taken on the spot). Tests: `TestHoldSweepWaitsForCalmAfterAFight`,
`TestHoldWalksBackBeforeRestingAfterAFight`, the reach check in `TestHoldSweepPullsAStragglerOnlyAfterTheDataStoodStill`.

**Zul'Farrak: seventh live run (zf-7, 2026-12-07, TBF #977).** With the round 5-6 policy the party stayed on the dais the whole time (0 deaths,
min z 43.0), but the event data stood at 3 and the hold sat at "0 of 4 down, 4 awake" for about 400 s until the 600 s pause: the four
awake units were inside the 30 yd read but past the sweep's reach (radius + 8 = 22 yd), so nothing was pulled, and their positions were not
logged. The sweep now has three tiers after 120 s of calm with flat data: a unit on the landing; else one the tank can shoot from the spot
(`pullback`, in sight and within its shot less the margin: the glue reads the lead bot's shot and the units' sight on a sweeping hold's step,
the stand-pull rules stay off in an event); else, after a second 120 s, any unit of the read (a walk, the party walks back before it rests).
The hold's status line lists up to three awake units off the circle with their positions and the sweep's wait. Tests:
`TestHoldSweepPullsAStragglerOnlyAfterTheDataStoodStill` (25 yd: shot, no sight, beyond the shot), `TestHoldNoteNamesTheUnitsOffTheCircle`. A unit new to the read (a wave group coming up while the data stays flat: zf-7 went 1 of 3 to 5 of 19 at data 3) starts the sweep clock again, so the walk tier never meets a group still coming (`TestHoldSweepClockRestartsWhenAUnitArrives`); the glue asks the per-unit sight only within 5 s of the sweep being due.

**Zul'Farrak: eighth live run (zf-8b, 2026-12-08, TBF #977).** The status line showed the four stuck units (7787 x2, 8876 and one more, 29-30 yd off at
1883-1888 1256, z 35-36, on the stairs; just inside the 30 yd read, so no shot reaches them: the tank's opener is 25-30 yd less the 5 yd margin) and the
walk tier pulled them after 240 s of calm (t=353, fight-end t=396, kills 6). The fight took the tank to (1857 1297), 30 yd west of the spot, outside the
point's window (Facts::seen false), and the post-fight rest was taken there for about 35 s (`holdRestAway` required `seen`); the party was out of place when
wave 2 (24 units, released by the data change when wave 1 died) came up, and all five died around the dais (z 41-47; t=483-504, Acolyte 8876, Zealot
8877, Drudge 7788) with full hp at the wave's start. `holdRestAway` no longer needs the spot in sight (`TestHoldWalksBackBeforeRestingFromOutOfSight`). Strength:
every run so far was level 46 with `gearup 46`; wave 2 alone is 24 units on an open plaza.

**Zul'Farrak: ninth live run (zf-9, 2026-12-08, TBF #977; level 50, `gearup 50`; the wave mobs are level 42-45).** The arrival wave peaked at 23 units and the party
killed 10, then eight 7787 stood at 1884-1888 1255-1256, z 35-36 (29-30 yd off, on the ramp below the lip: out of the tank's shot and, from the dais, probably out of
sight, since the ramp falls away past the landing's edge at y 1262), idle until the walk tier pulled them after 240 s (12 kills, party min 36%). Wave 2 came up
during the rest and the fight never ended again (30+ units in 90 s), so HoldStep's walk back never ran; the tank, sent by guard pick-ups bounded at 30 yd (live since #979),
chased down to (1894 1262, z 43) with the whole party at y 1260-1271; deaths 08:25:31-08:27:05, the rogue at z 22.8 and the mage at 1915 1271 z 39.9. Fix: the guard bounds at
radius + 4 yd and a fight leash (`HoldLeashTick`) orders the tank back to the spot every 4 s when a fight has it beyond radius + 6 yd, except the 60 s after the sweep's own
pull. Tests: `TestHoldLeashSendsTheTankBackInAFight`, `TestHoldLeashWaitsAfterTheSweepsOwnPull`, `TestHoldLeashExemptionEndsWithTheSweepsFight` (the exemption ends with the sweep's fight: it is cleared on the first tick out of the fight and counted down on every fight tick), `TestHoldLeashIsOnlyForTheEventsFight` (the hold reached, the event on, a tank for a lead, the lead within 60 yd of the spot). The hold spot is unchanged: a spot 8-10 yd nearer the stairs is the landing
(the crew's ground, where zf-3/4 wiped), and the units sit below the lip.

**Zul'Farrak: tenth live run (zf-10, 2026-12-08, TBF #977; level 50).** The party held the dais (0 deaths, no leash needed), killed waves 1 and 2 on the spot and the hold paused at its
600 s ceiling with "8 of 8 down, 0 awake": the script (`classic_instance_zulfarrak`: WAVE_1 3, PRE_WAVE_2 4, WAVE_2 5, PRE_WAVE_3 6, WAVE_3 7, KILLED_ALL 8) raises the
phase only when `IsWaveAllDead` (every summoned unit of the wave, alive anywhere), and the hold read 30 yd. The crew vanishing from the 60 yd creature dumps after t=555 suggests
the script reached its next phase, but no log carries the data value (now in the hold line), so which phase it stopped in, and where the straggler stood, is not known;
every stuck cluster seen so far stood at 28-30 yd, right at the old read edge. The read is now 50 yd (`kHoldReadYd`; the ranged and walk sweeps pull what it lists), leg 13 seq 0 gets
1200 s (`2026_12_08_00_tortoisebots_plan_zulfarrak_event_timeout.sql`, `test_zulfarrak_stairs_event` holds it to ten sweeps) and the hold line ends `; data N`. A straggler beyond 50 yd (the
stair base, y 1200-1226) is still unread: if the next run shows `data` flat with no unit listed, the next step is a scout walk.

## 6. The protection warrior's shield (kits)

Both RFC kits gave the protection warrior a two-hander in the off hand (level 18: Big Bad Basher 276887, level 22: Bronze
Battle Axe 7958, InventoryType 17), so the tank had no shield. Now: level 18 off_hand Bear Buckler 4821 (shield, green, req
18, ilvl 23; main hand Quilboar Toothpick 276888, already a one-hander); level 22 main_hand Blurred Axe 4824 (req 22, ilvl
27), off_hand Guardian Buckler 4820 (shield, green, req 20, ilvl 25). `rfc/strict_check_kits.py` now refuses a protection
warrior off_hand that is not InventoryType 14, and its lists gained what they missed (shields as prot armour, the one-hand
axe as a warrior weapon). Run on both files: 0 failures (dev's files: exactly the 2 two-handed off hands). The armory pickle
it reads was not on this PC: a stand-in was built from 70959 ItemSparse.db2 + Item.db2 and the TDB hotfix item rows.
