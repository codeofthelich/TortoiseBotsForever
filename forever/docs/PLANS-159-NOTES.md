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
| maraudon_orange | `2026_12_03_98` + `2026_12_06_02` sludge fix + `2026_12_06_03` vines fix + `_04` larva patrol + `_05` leg 0 live 9 + `2026_12_07_01` larva first + `2026_12_07_02` leg 2 live 11 + `2026_12_08_01` leg 2 live 13 + `2026_12_08_02` leg 2 live 14 + `2026_12_08_03` leg 2 live 15 + `2026_12_08_04` leg 2 review + `2026_12_08_05` leg 2 live 17 | 7 | 944 | 402 |

Maraudon (orange)'s `2026_12_06_02` migration (issue #929, the 2026-12-06 level-46 runs: two wipes and a back-off pause at run
steps 10 and 11, the run's step number being the 1-based index across the legs, so leg 0 seq 9 and 10) replaces leg 0's rows
only (44 steps, 24 pulls, 92 unit rows; the plan row, the other legs and `kill_first` stay, and `2026_12_03_98` stays
byte-identical for the regeneration test). Pull group 6 (two Creeping Sludges 12222) and pull group 7 (five) were walked in to
at 0 yd among neighbours: group 11 stands 12.9 yd from group 6, group 8 16.2 yd from group 7, and groups 6, 11 and 9 27-28 yd
from it, so one pull took two or three packs. Groups 6 and 11 (it sat on the way back, so it moves up behind group 6) now each
have a `pull stand` move 21-23 yd from their nearest sludge and 32 yd or more from every unit still alive (points of map 349's
navmesh with a walk between them; patroller 12243's lap through the cave, which is not in the plan, passes 10-15 yd from the
cave's later packs). Live run 2 (PR #935) passed both with no death (party minimum 21 % and 35 %) but wiped twice at group 7: its
fight held seven sludges (group 7's five and group 8's two, 16-18 yd from its nearest two, inside the 20 yd call-for-help ring, so
they wake together in either pull order; a pull walks the tank only to its pull range and the party fights at the stand, so no
stand splits them) and three of the first five deaths stood 2.5-9.4 yd from group 8's idle 5 yd Poison Shock pulses. Seven
elites are a wipe for a level-46 party, so **groups 7 and 8 are not fought**: their pull, stand and unit rows (7) are gone.
Groups 9 (four 12222) and 10 (three 12220) stand 19.5 yd apart, one more wake group of seven (no pull of three or fewer exists),
so they are skipped too (7 more unit rows: 106 - 14 = 92). No boss, door or key depends on them and no kept row of any leg is
within 26.8 yd (3D) of one of the fourteen sludges. The walk goes round them: group 11's stand (953 -292), three `bypass path`
moves (931 -262, 918 -256, 895.5 -277.3), each hop a complete walk on the map 349 navmesh (read with the forever-agent navmesh
planner on the test server's mmaps) and each of the three 26.8 yd or more from every skipped sludge. Group 12 (926.7 -312.4)
lies across a pool (water level -50.2, floor 3.3-3.8 yd under it over x 902-923, y -288 to -316: live run 3 had the move refused
as crossing liquid, and a priest died wading it at 917.3 -308.4), so the walk goes on four more `bypass path` moves down the dry
west shore (901.5 -296.6, 896.5 -303.9, 896.9 -313.1, 902.9 -319.1; floor cells the game's liquid query reported dry) and a
`pull stand` at 913.1 -319.8 south of the pool (3.9 yd or more from every wet cell scanned; the navmesh path of each hop crosses
no water polygon). That floor passes 16 yd from groups 13 and 14, inside the 20 yd wake ring: a live check must show whether
they stay asleep. The cave has one link to the rest of leg 0 (and to the floor below), a neck at about 924 -255, and it is
23.1 yd from group 10's westernmost sludge (932.0 -233.2): no walkable path keeps 25 yd there (the widest crossing on the
navmesh is about 23 yd), so the 14 yd hop between the first two bypass points passes at that distance, a margin of about a yard
against the 22 yd wake range of a level-48 creature (20 yd plus the levels above the party). `kill_first` keeps 12222: it only
orders the focus within a fight and keeps the entry out of crowd control and of deferral; it does not make a pack hit the party
at once. Eleven moves are added: two stands, the four bypass points and five route points that keep every leg-0 move-to-move hop
at 60 yd or less (including the 102.8 yd walk in from the entrance, seq 0 to 6, one of the plan's 32 load warnings; the other 31
are in legs 1-6 and unchanged).
Three Constrictor Vines 12220 that no pull row named (887.3 -278.7, 889.7 -282.2, 888.3 -275.1, rooted) stand 7.5-8.3 yd from the
west bypass point 895.5 -277.3: live run 3 fought them mid-move with the Celebrian Dryad 11793 whose patrol lap passes them, so
they are a `pull vines west` row of their own (radius 5 round 888.4 -278.6) right after the bypass point 918 -256, 35.3 yd from the
nearest vine (leg 0 is now 49 steps, 25 pulls, 95 unit rows). Live run 4b wiped at group 11 on the same rows run 3 passed (party
minimum 52 %): the held priest trailed the tank onto the pulled sludge's path 13.7 yd ahead of the stand, was hit and ran 27 yd
north-east to 16.6 yd from group 7 and 13.5 yd from group 8 (seven sludges woke), and the tank at 4-39 % health then ran onto
group 10's vines (2.8 yd). That is run behaviour (issue #945), not a row: the stand 953 -292 stays (22.6 yd from group 11, 39.4
yd from group 7), and flag 8192 would not hold the party on the Forever host (the run reads no tank shot range there).
Live run 5 (PR #935 at 831310271: 0 deaths, steps 0-30) passed group 12 from the stand and the neck groups, but the step 23 fight
engaged group 12 and group 14's three 12220 vines (921.98 -335.18, 915.16 -341.19, 915.77 -335.57), 17.8 / 21.5 / 16.0 yd from the
stand 913.1 -319.8 (nearest member 10.6 yd from them), and the vine pull at step 16 took the Celebrian Dryad 11793 with it. Group 12
(926.7 -312.4) is 23.2 yd from the nearest vine and 15.5 yd from the stand; the navmesh floor that reaches group 12 without passing
it is the one south of the pool (the way to its north-east side runs past the pack itself), so no stand keeps its pull 22 yd (the
wake ring of a level 48 creature) from the vines. Group 14 is therefore pulled first (`pull group 14`, the old row and unit rows
moved before group 12) and the `pull stand` row is repeated before group 12 so the party gathers again (leg 0: 50 steps, 25 pulls,
95 unit rows). Live run 6 (steps 0-30, 0 wipes, 1 unrelated death) pulled group 14 from 913.1 -319.8, 15.5 yd from group 12, and a 12219
of group 12 joined (4 engaged, party minimum 41 %). Live run 7 pulled group 14 from the dry bypass point of the step before it,
902.9 -319.1 (24.7 yd from group 12 and 25.0 / 25.3 / 20.9 yd from the vines, navmesh floor -48.9 (1.3 yd above the pool's water level
-50.2, 3.8 yd from the nearest wet cell), every hop to and from it a complete walk on the map 349 navmesh with no water polygon
(the straight walk from it to the nearest vine passes 22.9 yd from group 12, to the pack's point 22.7 yd; the eastern vine is itself
23.2 yd from group 12 and the walk to it passes 20.4 yd): the tank walked 21 yd to 912.0 -330.8 and pulled from 6 yd, the party
stayed behind and then spread round the vines' south side (898-910 -342 to -350, the rogue to 932.7 -347.4), where a Vile Larva 12218 of
group 15 woke (its nearest four are 23.1-27.8 yd from a vine; no larva stands closer) and killed the rogue, and the fight ended in the pool
(3 deaths, 1 wipe). Round 8: the stand before group 14 is now 909.0 -327.0 -48.6, a point on the tank's own walked line (between
902.9 -319.1 and 910.4 -328.9, cells the run stood on), 10.9 yd from the nearest vine, 22.9 yd from group 12 and 30.4 yd from the
nearest larva (the tank's engage point 7 yd short of the vine, 911.4 -330.1, is 23.4 yd and 26.7 yd; both dry, 7.9 and 11.3 yd from a wet
cell), and the four larvae within 30 yd of a vine move from group 15's row to `patrol` rows of the vines step (they may join, they never hold
the row; a spawn binds to one row and a pack row would take it first; group 15 is pulled after the vines and no way to it avoids the
vines' ground, so it keeps its other four larvae). Not planned: where the four other
members stand once the fight starts (run behaviour, issue #945); the stand-pull rule of PR #943 is not needed for this change. The
stand before group 12 stays 913.1 -319.8.
The `pull stand` rows are plain move rows: `AiPlayerbot.DungeonRunPullStand`, `StandClearance` and `StandDiscipline` (0 by default) only
switch the tank's firing-stand rule (`PullStandRuleOn`, `runtime/DungeonRunPolicy.h:13426-13430`), which also needs a ranged shot
range (`leadShotYd > kShotMarginYd`) that the Forever host never reads (`TbRunFacts.cpp:2399`), so the rows walk the same with every
setting of the three keys. The dryad is group 13's patroller (spawn 906.332 -335.134, path 800541290, lap through
894.6 -281.2 and 893.1 -281.4, 4.9-7 yd from the vines): its unit row is now a `patrol` row of `pull vines west` and leaves group 13,
which keeps the other dryad (904.478 -335.754, 11.3 yd from the nearest vine). That one is not idle: the world DB makes it the
formation member of the patroller (leader 20054129, member 20054128 at 1.955 yd, group AI 515), so it walks the lap with it and both
join every fight the patroller joins (live runs 5 and 6: 2 x 11793 + 2 x 12220 at the vines west, the first at the bypass point
918 -256, 6.5 yd from the lap's node 5); its pull row finds the pack gone. Not live-proved: whether group 13 stays asleep; the whole stretch past step 22 needs a live check.

Maraudon (orange)'s `2026_12_06_03` migration (issue #946, live run 8 of 2026-12-06) replaces the rows of legs 1 and 2 only
(leg 1: 26 steps with its rests, 8 pulls; leg 2: 316 steps, 44 pulls; the plan carries a count header again: 888 steps, 130 pull groups, 374 unit
rows). Constrictor Vines 12220 are rooted (their one spell, Entangling Roots 11922, hits a random hostile within 30 yd), so a vine
pack is fought where it stands. Leg 1 wiped at run step 56 (leg 1 seq 6): the old `path` moves seq 6-11 walked through the middle
of the room of groups 0-3 (three vines, the lasher, the two sisters, three vines) before any was pulled, nine elites in one fight.
They are gone; the room is cleared from its south-east edge one pack at a time (a `pull stand` at 950.0 -185.0 for group 3, one at
931.0 -158.0, every living vine 25.9 yd or more away and 12.9 yd from the south end of the sisters' patrol lap, for the lasher
and the sisters, then a `wait_clear` at that stand, radius 14, 300 s (a pull row alone is done once its units walk 40 yd off). The wait
binds the pull's spawns by spawn id except one that walks its own waypoint path: the patroller 20054327 counts only inside the
radius, and the wait holds on 20054326, which the world DB's `creature_formations` makes its member (1.76 yd, groupAI 515), so it
walks the lap with it; one at 948.0 -159.5 for group 0). Groups 4
and 5 (a ledge and the west corridor) are not reachable from the room: the map 349 navmesh walk from group 3 to group 4 is 265 yd
round by the north, and live run 8's pull of group 4 dragged the party through groups 6, 8 and 5 before it was skipped as out of
reach. They lie on leg 2's way, so their pull and unit rows move to leg 2, each with a stand; leg 1 goes from the room north to
group 6 (stand 960.0 -128.0), group 8 (stand 951.7 -84.9), group 9, group 7 and the boss. Leg 2 had no pull row before its 37th
step and its moves passed six packs (vines and lashers at 846-918 x, -112 to -250 y; the back-off at 853.3 -234.7 of the first
runs): every one is now a pull with a stand (`pull corridor vines`, `pull junction vines`, `pull west ledge vines`, `pull south
vines`, `pull south lashers` from 35.9 yd so they fight out of the vines' reach, `pull south-west vines`). Every new point and hop
is a complete walk on the map 349 navmesh. `test_maraudon_orange_vines_fix` replays the plan's three migrations and checks that
no move of legs 1-2 comes within 22 yd of a living vine, lasher or sister except a stand's own pack. Not live-proved: the sisters'
patrol lap reaches 13.7 yd from group 3, and group 4's ledge stands 20.7 yd (3D) from group 3's westernmost vine (group 3's stand and the
tank's engage point keep it 32.9 and 29.6 yd away; group 4 cannot be pulled first). Past 853.3 -234.7 (live run 8's pause at run step
97) leg 2 pulls six more packs from stands: four Noxious Slimes 12221 on the upper floor, five on the ramp, the 12224 below it, two
sisters west, five slimes on the lower floor and the 12223 to the north; the three patrol pairs whose laps cross that way (the slimes
20054580 with 20054573 and 20054336 with 20054341, the sisters 20054566 with 20054567) each get a pull of their own and a `wait_clear`
that binds them, at a spot on or beside the lap and timing out after two laps (a `patrol` unit row never holds a pull, and a pull
row is done once its units walk 40 yd off). In the wake check a unit that walks a lap counts as dead only after such a wait. The wake check covers every hostile creature spawn of map
349 no earlier row killed (the leg 0 patroller 13533, a `patrol` row of leg 0, aside), its spawn point and every yard of its patrol lap (a formation member walks its leader's; a spawn more
than 8 yd above or below is another storey), up to the 218 yd hop of leg 2. The sisters' lap ends 14.0 yd from group 3's nearest
vine and no stand on it keeps the living vines 25 yd off before group 3 dies: whether they join group 3 is the first live watch
point; the three vines west of
the junction (16.9 yd from the old point 906.9 -75.2, walked with no fight in live runs 1 and 8) are its one named exception.

Live run 9 (2026-12-06, rows of `2026_12_06_03` at cc4ef5bbe): leg 1's room went one pack at a time with no death and leg 2's vine
pulls up to the west ledge with none, but fight forward (after a won fight the run skips up to four plain moves to a pull within
30 yd of the tank) left out the stand of the south vines after the west ledge fight (party minimum 12 %): the south vines were
pulled from the ledge with an unrested party, two wipes and a back-off pause at step 91. Every pull stand of legs 1 and 2 that fight
forward could leave out (the last pull 45 yd or less away, plain moves between) is now followed by a `rest` row with the full-rest flag
(a rest row ends fight forward's run of moves; the party pulls at 95 %), and one comes between the junction vines and the west ledge
pack: legs 1 and 2 are 25 and 314 steps. `2026_12_06_04` (leg 0 only) gives the Spewed Larva patroller 13533 (spawn 20054127, path
800541270, 617 yd to the Noxxion room) a pull of its own after group 15 and a `wait_clear` at 917.64 -337.31 (radius 8, 510 s): it was a
`patrol` row of the vines step, never held a pull, and in run 9 fled from two fights, killed the hunter at 927.7 -362.3 and joined
three more (plan: 887 steps, 131 pull groups, 374 unit rows). The run-9 wipes at steps 11 and 16 are leg 0's #929 rows: step 11's fight
held four sludges (groups 6 and 11, 12.9 yd apart; run 8 drew two), step 16's six vines (the west three and group 10's, where the hunter
and the rogue died); the aborted first attempt had fought there minutes before, and run 8 passed both.

Round 7 (`2026_12_06_05`, leg 0 only, after `_04`): groups 6 and 11 are stand pulls (flag 8192, working on Forever since TBF #945:
the tank pulls from the stand with its ranged weapon and the party stays there), from stands in shot of their own pack and 39.5 yd
from the other (run 9's step 11 held all four sludges); the world DB gives the sludges and vines level 45-46, a 20 yd aggro ring for
the level-46 party. The cave's only navmesh portal to the west shore is the edge 924.3 -254.9 to 935.5 -249.9; its corner is the
farthest walkable point from group 10, 23.06 yd (3.06 yd over the ring; no crossing keeps more), and a bypass move now pins the walk
there. Fight forward's reach is judged with 25 yd of fight drift (55 yd): leg 0 gets a full rest before the stands of groups 6, 11 and
12 (before, so a stand pull's stand stays right before its pull), legs 1 and 2 three more after theirs (the lower slimes' stand, 58.7 yd
from the sisters-west pull, stays outside that reach). The larva's wait times out after 750 s, three laps: with the
larva alive at its timeout the run pauses. Plan: 894 steps, 131 pull groups, 374 unit rows.

Live run 10 (`2026_12_07_01`, leg 0 only): the larva patroller joined the fight at step 28, before its own pull at step 35, and the
tank chased it into the pool by group 12 (a move refused as crossing liquid, four members killed by the environment). Its lap crosses
group 14's vines (its second node is 2-6 yd from them), so the larva is now pulled right after them: a full rest, a pull stand at the
vines' spot (7.1 yd from the lap), a stand pull (flag 8192: the tank waits there while the patroller is out of shot) and the wait_clear
(750 s). Every leg 0 pull before it but group 14 keeps its stand and pack more than 20 yd from the lap (`_maraudon_larva_first_errors`).
The stand pull's gate also holds a pull while another waypoint patrol is within 40 yd of the tank or 30 yd of its unit's way; the only
one there is the Celebrian Dryad pair (path 800541290, its lap ends 11.5 yd from the larva's stand), so it now gets its own stand pull
right after the west vines, from the west shore point 895.5 -277.3 (4.0 yd from its lap), and a wait_clear (330 s, three laps); group
13's row and the vines' patrol row for it go (`_maraudon_larva_gate_errors`). Both waits outlast their stand pull: with the straggler
pull off a stand pull goes out within one loop; the wait then holds a patrol that walked off for up to three laps and pauses if it
still lives. Plan: 898 steps, 131 pull groups, 374 unit rows.

Round 10 (`2026_12_07_02`, live run 11: legs 0 and 1 cleared with no wipe; leg 2 stopped): the north sisters (patroller 20054566 on
path 800545660, 545 yd, about 218 s a lap, with member 20054567) were 62 yd from their pull point when the row came up, so the row
ended without them and the wait timed out with 20054567 alive. Their pull is now a stand pull from 868.0 -170.0 (3.4 yd from the
lap's south node) after a full rest, and the wait holds three laps (660 s); the 12223 before them is pulled from 853.3 -191.5, off
the sisters' lap. The 218 yd hop to 787.7 30.7 walked the sisters' corridor past five packs no row named and wiped at 850 -30 to
sisters and Noxious Slimes; it is now the navmesh walk with a stand, a full rest and a pull for each pack within 22 yd of it (12224
840.9 -148.7, 12223 849.0 -113.4, slimes east formation 20054458, 12223 831.3 -94.1, 12224 812.6 -37.3, slimes north formation
20054479). The Spewed Larva 13533 still escapes at 0-13 %: it runs back along its own path past the flee finish's 30 yd leash and
comes back whole; no plan row could make that a kill, so the run leader now finishes a wait's own running guard up to 60 yd from
the wait's spot (#946 round 11). Review of round 10: the slimes east get their own stand 864.0 -159.0 (25.5 yd from the nearest
slime, 65 yd from any other live pack), and the walk to the 12223 corridor stand bends through 848.0 -150.0 to stay 26 yd off them.
Plan: 925 steps, 137 pull groups, 387 unit rows.

Round 15 (`2026_12_08_01`, live run 13: legs 0 and 1 cleared again; leg 2 wiped at the south vines): the party rested 19.9 yd from
the nearest south vine and the tank walked round the vines into the south-west vines' ring (a fourth vine held the fight). The south
vines are now a stand pull from 893.8 -202.8 (28.0-34.3 yd from them, 30 yd or more from the south-west vines), with the rest on the
stand. Plan unchanged in size: 925 steps, 137 pull groups, 387 unit rows.

Round 17 (`2026_12_08_02`, live run 14 from leg 2's start): the south vines' stand pull held (no wipe). The slimes ramp (five Noxious
Slimes of one formation, no split) wiped the party three times with no slime killed: the walk in fought on the ramp and a member fell
to the Cavern Shambler below. It is now a stand pull from 802.3 -240.3 -62.2 on the upper floor (28.1 yd from the nearest slime),
with the rest on the stand. The arrival wipe at leg 2's first point was the start at leg 2: every pack there is a leg 1 pull row
(groups 8 and 9), killed before leg 2 in a run from step 0. A run started at leg 2 should start from leg 1's start (step 60) or have
those packs cleared. Five elite slimes level 46-47 at once stay hard for a level-46 party: level 47-48 is the safer level for this leg.

Round 18 (`2026_12_08_03`, live run 15 from leg 1's start, level 46): the south vines' stand pull held again. The slimes ramp
wiped the party once more, now from the stand pull: the deaths lie at 770-791 -182..-226 on the ramp and below, so the fight
did not stay at the upper stand (the tank's pull walks in for its shot and the stand's leash lets the tank go past 20 yd), and a
member died 5 yd from the slime pair west, so that pair joined; no slime died in either run. Five elite slimes at once are more
than a level-46 party wins: leg 2 wants level 48 (47 at the least), and the ramp row stays a stand pull. The wipe at leg 1's
first pull was the start at step 60: leg 0's seq 52-56 (larvae, lashers, vines by leg 1's opening walk) were never pulled in
that run; a run from step 0 kills them (pinned by a test). The north sisters never came within 60 yd of their pull in 840 s
(as in run 11): their pull is plain again, with no wait. The approach walk before group 14 (run 15's back-off at its step 290)
now pulls each pack beside it: two sludge formations (stand pulls), the trickster formation and two Cavern Lurkers. Plan: 939
steps, 142 pull groups, 401 unit rows.

Round 19 (`2026_12_08_04`, review of round 18): the north sisters' lap rows match the navmesh (all 16 legs of the 555 yd lap
walk), but both runs met the pair only on the lap's north half (run 11 between nodes 5 and 6, run 15 at the 12224 north pull,
where it died), and in run 15 it never came within 60 yd of its spawn in 840 s. It is now pulled there: a stand pull from the
12224 north stand right after that pull, with a 450 s wait. Group 14's patrol (whose lane passes 11-21 yd from the approach walk's
end and the sludges-west stand) is pulled first from the 718.7 -105.3 stand with a 300 s wait, and leaves group 14's row. Plan:
944 steps, 143 pull groups, 402 unit rows.

Round 21 (`2026_12_08_05`, live run 17 from step 0 at level 48: Celebras killed): the slimes ramp's stand moves to 795.0 -243.5
(27 yd from the lower slime pair's lap; the old stand was 22.8 yd from it and the run lost the tank and the healer there). The
approach sludges (formation 20054587, four Creeping Sludges, about 6 200 health each, a 5 yd poison cloud every 22-26 s) wiped the
party once at the stand pull and fell on the third try: they cannot be split (formation AI 3: they assist each other) and cannot
be walked round (no navmesh point 24 yd or more from them between y -160 and -139: the passage runs through them), and the stand
pull and the rest before it are already there. Recommended level 50 for this plan (Maraudon's range is 45-55); crowd control (AiPlayerbot.DungeonRunAutoCc) is the alternative at a lower level.

Maraudon (purple)'s `2026_12_09_05` migration (issue #1043, the 2026-12-07 first live run from step 0 at level 48: three wipes and two back-off
pauses at run step 147/148, 17 member deaths) rewrites leg 0 only (556 -> 614 rows; plan 1556 steps, 140 pull groups, 399 unit rows; the
`2026_11_23_18` bytes stay). The first pass's walk east from 640.0 -110.7 to 689.9 -107.1 passed packs the draft only pulled on its way back
(old seq 337, 339-342, 380, 381): the three Creeping Sludges 12222 of formation 20054657 (664-676 -109..-111, on the walk), the Cavern Lurker
12223 at 699.2 -89.1 (17 yd off it) and the lurker patrol of lane 800546520 (12223 + 12237 along y -82..-101, x 627-768, the corridor the walk
runs beside), the tricksters and two more lurkers further east and the four sludges of formation 20054587 (the same packs the orange route
pulls at its leg 2, #946). They are now pulled first, west to east, each from a point of the plan's own walk (all on the map 349 mesh,
`forever/data/maraudon-purple-mesh-points.tsv`): group 55's two sludges (a plain pull, as before), the patrol from 636.0 -113.6 with a 300 s
wait (two laps; that stand is 18.9 yd from the lane and 23.1 yd from group 56's lurker, pinned), group 56's lurker from the same stand, the
west sludges from 640.0 -110.7 (24.1 yd), group 40's lurker from 680.0 -107.8 (26.8 yd), the five tricksters from 704.0 -106.1 (33.9 yd),
the north lurker 20054645 from 718.7 -105.3 (31.7 yd), the lurker 20054641 from 737.0 -106.5 (28.5 yd) and the four sludges from 746.7 -128.0
(28.0 yd). The walk back west over the cleared corridor is moves. The remaining joiner findings are in
`forever/data/plans/maraudon_purple-clearance-pins.tsv` (two, with reasons). Round 2 (the first pass beyond 772.8 -170.7): the 12221 patrol lane 800545800 is pulled from a stand at 766.7 -146.2 with a 300 s wait, and the
12221 camps at 763-805 -184..-250 are pulled before the walk reaches them from stands at 769.7 -189.9, 794.0 -229.0, 784.9 -201.5, 792.1 -218.8,
805.5 -197.5 and 787.5 -184.9 (points mesh-probed; 794.0 -229.0 and 805.5 -197.5 are over shallow water, watch them live), and joiners inside
16.5 yd are merged into the pull rows (seq 255, 297, 418). plan_clearance finds nothing on the rows the migration changed except the two
pins. Not changed: the draft route after seq 206 (vines 12218-12220, critters 2914, lanes 800546930/800547210/800547330/800543620 that no
row pulls, and the packs pulled only on the return pass) still has 315 plan_clearance errors in leg 0 (the test holds that count down); it
needs mapping with .gps runs, not more rows from the spawn list. The pulls 13141/13142 near seq 140 and group 54 are still fought in
passing; the next live run meets them. **Recommended level 50 for this plan**
(Maraudon's range is 45-55; at 48 the sludge formations can wipe the party; crowd control, AiPlayerbot.DungeonRunAutoCc, is the alternative
at a lower level), as for Maraudon (orange).

The live check marp-139's `2026_12_10_02` migration (2026-12-09, level 50, AutoCc off, stall guards on: one member death at step 143, two
pauses) pulls the first pass's approach packs before the walk: groups 43, 42, 53, 55, the single Snake 2914 and group 54 (the walk met them
at 688.9 -164.7, 669.3 -153.0 and 633.7 -167.7 within 5 yd and group 55's sludges at 9.5 yd, with group 54's two tricksters joining), and the
rows that owned them on the way back (old 401, 406, 407, 440, 441) are moves. The tricksters' stand (old 166) is a plain pull: their spawn
11791 20054636 walks a one-point path, so the stand gate waited 130 s for a patrol that never moves. The old 207-254 detour and group 18 are
gone: it pulled nothing, walked past ~70 unowned vines and into the Spewed Larva 13533, which the Maraudon instance script respawns 4 s after
every kill (nothing on ForeverCore destroys the spewer); group 18's ledge is reached only through that corner. Leg 0 without pins: 315 -> 220
clearance errors.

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
Migrations 90–98 were already applied in the [PR test run](https://gitlab.com/tortoisebots/TortoiseBotsForever/-/merge_requests/864),
so their bytes, including headers, remain unchanged. The additive migration
`2026_12_05_90_tortoisebots_high_plan_needs.sql` clears inherited item requirements
for the five high-dungeon replacements, which define none; 95–98 already clear
`ai_dungeon_leg_need` and name `low_plan_events.py` correctly in their headers.

Sunken Temple's 2,348 → 4,328 steps are intentional: **1,979 retrace moves and
one barrier check**, with no duplicated combat or companion rows. See the
[route accounting and limits](low-plan-events.md#sunken-temple-route-accounting).
The test run loaded all nine plans but did not reach their new event sequences;
end-to-end completion, reverse-path walkability and recovery remain unproven.

Dire Maul (north)'s `2026_12_09_00` migration (issue #1001, the first live run on 2026-12-07: 5 bots at level 60, furthest run step 45
of 151, 16 of 71 pulls, one full wipe) replaces leg 0's rows (51 steps became 65, 71 pulls and 244 unit rows unchanged) and moves
one point of leg 4. The run's step numbers in a pause line are the 1-based index, so "the pack of step 20" is leg 0 seq 19, pull
group 6: the Gordok Brute 11441 (guid 20134802) that walks the patrol loop 801348020 down the entrance corridor (x 293-311, y -64
to -13, z -3.9). It stood at the loop's end, 24-25 yd from the walk's first hop, joined the opening fights (the hunter and the
rogue fought it on arrival) and held every point the full-wipe return could land on, so the return was refused. It is now the
fourth pull (after group 0, the corridor Brute and group 1), a stand pull (flag 8192) from 303.5 11.5 -3.7 after a rest to full: 25.5 yd from the loop's end, inside a ranged pull's
shot and outside the aggro ring, before anything leaves the entrance. The deaths of steps 4 and 5 came from the opening walk
itself: it went down the north ramp and along the hall floor (z -25) to the east ramp, 6.5 yd from pull group 16's Mage-Lord, 6.9
yd from pull group 18's Mastiff, 19.5 yd from Guard Mol'dar and across the loops of the two Mastiff packs of pull groups 3 and 10
(paths 801890540 and 801894480, 13036 formations 20189054 and 20189448; every loop point inside x 340-433, y -57 to 63, both loops
pass 343-352 16-37 at the ramp's foot). The hall is now cleared from stands before the walk crosses it, patrols first: both
Mastiff packs from the ramp at 326.5 9.5 -13.1 (25.3-26.0 yd flat from every segment of both loops, 3D 27.9-28.7 from the loop nodes 351.7 16.3 and 352.0 19.0; their pull
rows keep the old radius but sit on those two loop nodes, within the 55 yd the run reads, and their unit rows stay on the spawns,
like Dire Maul East's tangler), pull group 16 from the ramp foot at 337.0 10.93 -19.4 (25.7 yd from its nearest unit) and pull group
18 from 384.0 22.0 -25.83 (26.8 yd from its nearest unit, 33 yd from Guard Mol'dar), each after a rest to full; the lane east then runs
30 yd or more from Guard Mol'dar. Their old pull rows (old seq 11, 32, 46, 49) are gone. The hop beyond (up the east ramp to pull group
2 and back along the old rows) is unchanged. Step 45 (343.7 13.1 -15.4, now the foot of the north ramp for pull group 17) was 6.1 yd above
the mesh and is now 341.33 13.05 -21.03; leg 0 seq 13 (361.6 -18.7 -19.8, 5.2 yd off) and leg 4 seq 7 (z 33.4, 4.1 yd off) are snapped
too, and the probe's list of every move point is forever/data/dire-maul-north-mesh-points.tsv (largest offset 1.3 yd, every hop between
two consecutive move rows a complete walk). Considered and not done: the upper floor route to pull group 2 (a complete mesh walk along
the entrance corridor north and east along y 107-121) runs through leg 1's packs (two Mastiffs 0.1-1.9 yd from the walk at 348 119,
three at 390-396 103-109). The entrance corridor's long-loop Brute 20197229 (loop 801972290, 32 nodes: the whole corridor, over the stand and the rests) is
not left to wander: its formation (it and the Mastiffs 20199600 and 20199602, leg 1's old pull group 18, leg 1 renumbered) is the
second pull of leg 0 (after the arrival group 0, before group 1), a stand pull from the entrance stand before the first rest (the stand cannot leave a loop that is the only lane;
param 22, since the default 40 yd clearance would hold it while pull group 6's Brute stands 25.6 yd away at its loop's end), and pull
group 6 is the fourth. Known limit: the two Mastiff stand pulls (leg 0 seq 11 and 14) shoot from the ramp 326.5 9.5 -13.1, 28.0 and 28.7 yd (3D) from the
closest points of their lanes, and the run's in-shot range is the lead's ranged opener less 1.5 yd; a lead with no ranged opener, a shorter one or
no sight to the lane falls back to the plain pull's walk into the hall. No plan row can forbid that walk yet (a per-row stand-pull
no-walk flag is proposed on #1010). Not changed: pull group 17 at the end is still a plain pull (the run did not reach it) and legs 1-4 are unrun. Pull group 16 stays after the Mastiff packs: it stands 4-9 yd off their lane, and every stand within its shot is under 20 yd from a loop,
so its stand (337.0 10.93 -19.4) is used once both loops have no patroller. The plan test is
`test_dire_maul_north_live_fix`, which also runs forever/tools/plan_clearance.py (the shared walk/stand clearance check) over leg 0
with no waiver (the 16 alternate spawns on group 0's positions left out as twins).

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
| dire_maul_north | `2026_11_23_14` + `2026_12_09_00` live 1 fix (TBF #1001) | 5 | 166 | 244 | 239 / 5 / 0 | 29 / 0 / 0 | ok, 243 points on the map 429 navmesh; after the live fix every move point is within 5 yd of it (forever/data/dire-maul-north-mesh-points.tsv) |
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

Razorfen Kraul's roogug leg (TBF #1045, the dev run rfk-dev-1-2003 paused at run steps 29 and 38): `forever/tools/plan_clearance.py`'s joiner rule found leg 0 rows 29-41 pulling packs that stand 12-18 yd from the next one, so each pull brought its neighbour. `2026_12_08_01_tortoisebots_plan_razorfen_kraul_roogug_joiners.sql` (rows only, leg 0 seq 28-42; a later row stays) turns each cluster into ONE pull row that owns every unit that would join: groups 20-22 are one fight (4532, 4518 x2, 4532), group 23 keeps its row (the 4525 20087384 13.7 yd from it joins its fight and is pinned; its unit row stays leg 3 pull group 8: a spawn has one unit row), groups 25-27 and 28-29 are one fight each; rows 28-41 become 28-36 and the Roogug boss row (6168 with his two kill-first escorts, seq 42) moves to seq 37. Group 10 keeps its row (a wider radius took Roogug's escort 20087334 into the pull). The walkers and far joiners no row can require (the 4442 20087345 on lane 800873450, the 4516 20087336 past group 10's radius, the 4515 20087379 on lane 800873790: a pull waits for a required unit that is out on its lane or past its radius, so none is a unit row), the 4516 20087363 on lane 800873630 (pulled by leg 1 pull group 39) and the corridor patroller 4514 20087392 of lane 800873920 beside the unchanged rows 25-27 (its camp is 87 yd east, no stand point is 25 yd from its lane, a unit row must stand within 15 yd of a spawn) are pinned with reasons in `forever/data/plans/pins-razorfen_kraul.tsv`: the test `forever/tools/test_rfk_roogug_1045.py` applies the migration over the plan file, runs the clearance on leg 0 seq 24-37 with unpulled lanes enforced, checks no pin outlives its finding, that no other row's spawn of a pull's entries stands in its radius, and that the boss row survives; BEFORE the plan file's own rows fail the same check. Not live-checked; the run-side death loop is the paired run PR.

Razorfen Kraul's leg 0 order (TBF #1045 round 2, the run razorfen-kraul-full-1747): step 17's mound pack (groups 12 and 13, 2106-2112 1550) is reached from the east (2145.3 1537.3), but the row before it stands on the lower floor, so the only walk the plan then had to the mound was a 300 yd loop through legs 1-2, past their packs and 3.5 yd from Aggem Thorncurse's spawn (20087357); the lead ended both tries on the lower floor at 2115.4 1439.7 and 2167.4 1517.6, where the step could not be skipped and step 18's teleport was refused (rfk-dev-1-2003 walked the same loop and only got on by skipping the pack). `2026_12_10_04_tortoisebots_plan_razorfen_kraul_terrace_order.sql` rewrites leg 0: the terrace (groups 14 and 15, 7.8 yd apart) is walked up from the lower floor by the ramp rows 11 and 10 already use (17-19), pulled from the stand at 2070.44 1565.58 (21); the mound is one pull (groups 12 and 13, 12.9 yd apart) walked in from the east after the roogug stretch (38-39); the roogug rows shift by one and the Roogug boss row moves to 40. Leg 0 is 41 rows, the plan 449 steps and 107 pulls; `forever/tools/test_rfk_roogug_1045.py` reads the shipped rows and `forever/tools/test_plan_rows_forever.py`'s terrace check pins the order. The pins file follows the new seqs.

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

**Zul'Farrak: leg 8 pull group 0 (2026-12-06, TBF #941).** The pack at 1636-1644 1105-1110 is 3 Sandfury Blood Drinkers (5649,
Blood Leech, a 10 yd drain), a Witch Doctor (5650) and a Shadowhunter (7246). In the first full run the party came off the
Witch Doctor camp at 36 % health, rested about 30 s and pulled it 2 s after reaching the stand with no rest of its own: five
deaths (three Blood Drinkers and two Skeletons of Zum'rah from Velratha's room) and a wipe at step 91; the second try rested to
the ordinary lines first and cleared it (kills 2, party minimum 61 %). The stand (1633.6 1130.7) was 21 yd from the pack,
26 yd from pull group 1's Blood Drinker and 35 yd from Velratha's room, so the fight ran on into the next pack. The 12-06 zf-2 run that "looped" at this step started by teleport at step 85 with legs 0-7 uncleared, so
every walk-back from the entrance pulled the packs of those legs: it is not a plan result. The ids: 5648 is the Sandfury
Shadowcaster, 5649 the Blood Drinker, 5650 the Witch Doctor. Fixed by `2026_12_06_01_tortoisebots_plan_zulfarrak_leg8_pull.sql`:
the pack is pulled from a stand 1614.5 1108.5 on the walk to the old stand (21.8 yd from the nearest unit: inside a 30 yd opener's reach less the run's 5 yd margin with 3.2 yd to spare for a walk's 3 yd arrival tolerance, so stand discipline does not search a closer stand; 55 yd from the next pack, 64 yd from Velratha's room; the walk to it from the route point before is complete on the server's navmesh query and the point is 0.08 yd off the mesh), after a
`rest` row with the full flag (1048576) on the route point before it (1599.2 1097.067, 38 yd from the pack; the stand stays the move right before the pull, so the stand discipline still finds it); a full rest that runs out its 60 s under the ordinary end lines pauses the run (`DungeonRunPolicy.h`, tested in `test_dungeon_run_policy.cpp`); the scarab 7269 (spawn 20081600 at 1609.93 1119.82, random movement, 5 yd wander, hostile: the zf-13 fight-ends name it) stood 11 yd from that stand with no row owning it, so a pull row for it comes first, from a stand of its own 14.8 yd from its spawn (seq 4 and 5), and the party walks back to the rest point (seq 6) to rest there (seq 7); the Witch Doctor 5650 that patrols past group 1 (spawn 20081598) was owned only by leg 9's first pull and joined group 1's fight, so it is now a `patrol` unit of pull group 1; the old stand was the move right before pull group 1 in the first version of this fix and so became its authored stand, 26 and 36 yd from its Blood Drinkers, out of a 30 yd opener's reach: pull group 1 now has a stand of its own at 1627.5 1145.7 (21.7 yd from both). Rows are: scarab stand 4, scarab pull 5, move back 6, rest 7, stand 8, pull group 0 seq 9 (step 94), pull group 1's stand 10, pull group 1 seq 11, pull group 2 seq 14, the boss seq 15; pinned by
`test_zulfarrak_leg8_pull_group0` in `forever/tools/test_plan_rows_forever.py`. Not done, on purpose: the run has no line-of-sight
or range pull (the stand-pull gate needs the tank's shot range, `leadShotYd`, which this build does not read) and a split by
entry does not split a social pack. The shared patrol lanes stay too: a Soul Eater 7247 walks the whole route and a patroller 8095's lane passes within 7 yd of the stand, and no step owns either, so they can reach the rest at the stand (the old stand had the same lanes). The plan's crowd control lists (`cc_priority` 7246,5648) are unchanged, and the live check
should say whether the Witch Doctor also needs one.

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

Every plan fix runs plan_clearance.clearance on the legs and rows it CHANGES (`scope=scope_rows(...)`; `python3 forever/tools/plan_clearance.py <plan> --scope 2:40-73 --pins <file>`). The helper reports risk, not proven wipes (the plans proven clean live still give hundreds of errors, Deadmines 309), so it is not a whole-plan gate: every error on the changed rows is fixed or pinned in the plan's pins file (`load_pins`: leg, seq, kind pack|lane|join, id, floor_yd, class, reason; `unused_pins` lists pins nothing needs), warnings are printed and read, not enforced, and untouched legs and untouched plans are not required to pass. Walks and rests under 10 yd of a living unit or lane are errors (10-15 yd warnings), stands under 25 yd, a joiner within 16.5 yd of a pull's own units; a lane no row pulls is only a warning. Test: forever/tools/test_plan_clearance.py.

## Shadowfang Keep spawn list (TBF #1078, 2026-12-08)
`spawns-map33.tsv` still held the Deathsworn Captain pool (20018183 entry 3872, 25072732 entry 3873, both at -185.458 2139.980), which ForeverCore's duplicate-boss fix (`2026_11_19_61`, `_95`) deleted. Leg 6 step 51 had a unit row on that spot. The spawn list now drops both, adds 21176400 and 21176500 (entries 211764 and 211765, normal spawns in the live world DB) and leaves out 20002349 (entry 14682), a game-event spawn of event 81. `2026_12_09_02_tortoisebots_plan_shadowfang_keep_spawns.sql` is the plan tool's output on the applied `2026_11_23_27` file (its own fix for the gossip row is kept, not re-run): the unit row on the pool goes and step 51 keeps its two other 3873 units.
Lane geometry (not fixed here, pre-existing): the approach and the leg 6 stands pass living patrol lanes of 800164430, 800992910, 800182410 and 800179010 within the joiner distance, and the pack at -192 2129 stands 4-9 yd from those patrollers. The reorder attempts of PR 1089 (rounds 2-3) were reverted; the facts and the decision are in issue #1095.

## Ruins of Lordaeron spawn list (TBF #1078, 2026-12-08)
Spawn list (TBF #1078, 2026-12-08): `forever/data/plans/spawns-map2999.tsv` now matches the live world DB, which adds the six Cadaver spawns of `2026_11_05_99` (entry 250621, normal difficulty listed as `1,201`) and the patrol paths of 21300100 and 21300209 (paths 213001000 and 213002090). The plan rows are unchanged by the re-anchor. The earlier note of four missing trash spawns (43000409-43000412) did not hold: 43000410-43000412 were already in the list and 43000409 is not in the DB.
