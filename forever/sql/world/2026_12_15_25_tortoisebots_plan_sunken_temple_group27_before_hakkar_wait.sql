-- sunken_temple (map 109), leg 0 seq 42 + seq 44 and leg 1 seq 385, after st-full6-1309 (level 54, AutoCc=0, StandPullPreCc=0,
-- StallGuards=1, LosPull=1, plan + st-r9 + st-r10 + st-r13): 3 pauses at step 45, all "waited 490 s; 5708 spawn 20034520 (walks
-- its waypoint path), 5708 spawn 20033621 (walks its waypoint path) still alive". Step 44 held its two spawns 60 s from the stand
-- -384.0 21.3 (one walker 42.8 yd out, past the 35 yd patroller read) and cleared; the wait's walker pull (WaitWalkerToPull) never
-- fired in 1470 s: on the stand's whole reach of the ring (node 9 -> 10 and 11 -> 12) the walker has the Slime Maggot 1090122 or
-- group 27 within 15 yd (othersNear), and the future pull row leg 1 seq 385 (group 27, radius 13.6 + 10) covers it as a live pack
-- footprint (PointNearLivePack reads plan rows by step index, alive or not). st-full4/st-full5 passed only because a walker was
-- near node 9 when step 44 began.
-- Fix: group 27 (Oozeling, two Slime Maggots, Murk Worm) is pulled in leg 0 seq 42 (was a path point 3 yd off the 41 -> 43 line;
-- leg 1 pulls it from the same side), and the Slime Maggot 1090122 (3.75 yd from node 9, inside the seq 44 radius 5) becomes a
-- unit row of seq 44. Leg 1 seq 385 becomes a move at the seq 384 stand (no footprint). The stand then reads ~33 yd of each lap
-- (node 9 to 33 yd past it) with nothing within 15 yd, outside every live footprint, 16.8-25 yd from the tank: the walker pull
-- fires there. Counts: 4357 steps, 101 pull groups, 343 unit rows (+1). Idempotent: every statement writes fixed values.
-- sunken_temple: map 109, 8 legs, 4357 steps, 101 pull groups, 343 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -398.300, `y` = 29.760, `z` = -148.800, `radius` = 13.600, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '5226,8311,8257', `comment` = 'pull group 27 (moved from leg 1 seq 385): it stands on the Spawn of Hakkar lap the seq 45 wait watches; alive (or as a later pull row) it blocks the walker pull there (st-full6-1309)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 42;
UPDATE `ai_dungeon_step` SET `entries` = '5708,8311', `comment` = 'pull the Spawn of Hakkar patrollers 5708 (spawns 20034520, 20033621) and the Slime Maggot 8311 1090122 at lap node 9; a walker not here yet is left to the seq 45 wait (st-full3, st-full6)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 44 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -374.133, `y` = 20.267, `z` = -148.830, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 28 approach: group 27 is pulled in leg 0 seq 42 since st-full6-1309'
    WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 385;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 42;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 385;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 44 AND `idx` = 2;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('sunken_temple', 0, 42, 0, 8257, -397.346, 29.490, -148.802, 'pack', ''),
('sunken_temple', 0, 42, 1, 8311, -398.828, 26.548, -148.802, 'pack', ''),
('sunken_temple', 0, 42, 2, 5226, -398.737, 33.235, -148.802, 'pack', ''),
('sunken_temple', 0, 42, 3, 8311, -405.984, 21.357, -148.719, 'pack', ''),
('sunken_temple', 0, 44, 2, 8311, -380.655, 48.423, -148.718, 'pack', '');
COMMIT;
