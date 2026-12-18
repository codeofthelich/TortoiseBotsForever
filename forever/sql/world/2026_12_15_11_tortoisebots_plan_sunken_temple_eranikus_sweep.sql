-- sunken_temple (map 109), leg 7 Shade of Eranikus, after st-full4-2320 (full run, level 54, AutoCc=0, StandPullPreCc=0;
-- 0 deaths, 0 wipes, 0 pauses for steps 0-4326, 6 h 43 min): at the Shade's first pull (step 4327) the tank and 3 more died
-- (killers: Nightmare Wanderer 5283 x2, Nightmare Whelp 8319, the Shade); full-wipe return, the retry killed him.
-- Cause: the core's Eranikus encounter (classic_instance_sunken_temple.cpp, CLASSIC_ST_TYPE_ERANIKUS IN_PROGRESS) zones
-- into combat every living DB spawn of 5277, 5280, 8319 and 5283 within 300 yd of the Shade, and those spawns respawn
-- after 7200 s (creature.spawntimesecs). The leg 1 and leg 2 dragonkin packs (groups 9, 16, 17, 24, 25, 26, 29 and leg 2
-- groups 0, 1, 5; 137-302 yd from him) were killed 4-6 h earlier and were back; the run met respawned ones on the leg 7
-- path at steps 4307, 4309 and 4311 (unplanned fights) and the rest charged the Shade's fight.
-- Fix: after leg 7 group 0 the walk sweeps those ten pack spots with re-pull rows (the old rows' point, radius and
-- entries; no unit rows: every spawn there keeps its leg 1/2 row; a row with nothing alive clears at once), back on the
-- leg 7 path, then a rest to the full lines 77 yd north of the Shade before his pull.
-- seq map (old = the plan after 2026_12_14_93): leg 7 seq 0-17 stay; new 18-45 the sweep (10 re-pulls, 18 moves on
-- existing plan points); old 18-23 -> 46-51; new 52 rest; old 24-25 -> 53-54 (the boss unit row moves with seq 25).
-- Idempotent: every statement writes fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4357 steps, 101 pull groups, 342 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 7 AND `seq` BETWEEN 18 AND 99;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'sunken_temple' AND `leg` = 7 AND `seq` BETWEEN 18 AND 99;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('sunken_temple', 7, 18, 'pull', 0, -542.930, 94.310, -90.870, 17.500, 0, 0, 0, 0, '5277,5283', 're-pull group 9 (leg 2 seq 319; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 19, 'move', 0, -514.947, 97.676, -92.978, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 20, 'move', 0, -472.142, 123.972, -92.615, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 21, 'pull', 0, -512.120, 124.270, -91.310, 14.100, 0, 0, 0, 0, '5283,5277', 're-pull leg 2 group 1 (leg 2 seq 2; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 22, 'pull', 0, -476.290, 128.490, -91.620, 17.200, 0, 0, 0, 0, '8319,5283', 're-pull leg 2 group 0 (leg 2 seq 1; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 23, 'move', 0, -469.333, 149.333, -91.230, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 24, 'move', 0, -478.860, 152.350, -91.150, 0.000, 0, 0, 0, 0, '', 'sweep: group 5 approach'),
('sunken_temple', 7, 25, 'pull', 0, -504.740, 160.560, -90.890, 18.400, 0, 0, 0, 0, '5280,5283,5277', 're-pull leg 2 group 5 (leg 2 seq 234; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 26, 'move', 0, -469.333, 149.333, -91.230, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 27, 'move', 0, -426.667, 128.000, -91.330, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 28, 'move', 0, -428.000, 132.000, -91.300, 0.000, 0, 0, 0, 0, '', 'sweep: group 16 stand'),
('sunken_temple', 7, 29, 'pull', 0, -429.440, 161.150, -90.870, 18.800, 0, 0, 0, 0, '5277,5283,5280', 're-pull group 16 (leg 1 seq 200; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 30, 'pull', 0, -426.430, 125.000, -91.410, 14.700, 0, 0, 0, 0, '8319,5277', 're-pull group 17 (leg 1 seq 198; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 31, 'move', 0, -396.533, 110.667, -90.830, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 32, 'move', 0, -395.200, 109.067, -90.830, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 33, 'pull', 0, -397.910, 93.470, -90.990, 22.500, 0, 0, 0, 0, '8319,5277,5283', 're-pull group 29 (leg 1 seq 195; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 34, 'move', 0, -395.200, 81.600, -90.830, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 35, 'move', 0, -404.080, 77.000, -90.960, 0.000, 0, 0, 0, 0, '', 'sweep: group 24 approach'),
('sunken_temple', 7, 36, 'pull', 0, -422.940, 67.210, -91.350, 15.300, 0, 0, 0, 0, '8319,5283', 're-pull group 24 (leg 1 seq 336; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 37, 'pull', 0, -458.320, 71.340, -92.940, 17.100, 0, 0, 0, 0, '8319,5283', 're-pull group 25 (leg 1 seq 337; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 38, 'pull', 0, -424.830, 21.230, -90.870, 23.900, 0, 0, 0, 0, '8319,5283,5277', 're-pull group 26 (leg 1 seq 338; spawntimesecs 7200) before the Shade: his pull zones in every living 5277/5280/8319/5283 within 300 yd (st-full4 wipe)'),
('sunken_temple', 7, 39, 'move', 0, -417.867, 42.667, -90.830, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 40, 'move', 0, -396.800, 79.467, -90.830, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 41, 'move', 0, -399.277, 96.719, -93.539, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 42, 'move', 0, -449.182, 99.612, -94.594, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 43, 'move', 0, -465.067, 100.533, -94.930, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 44, 'move', 0, -514.947, 97.676, -92.978, 0.000, 0, 0, 0, 0, '', 'sweep path'),
('sunken_temple', 7, 45, 'move', 0, -540.800, 81.333, -90.830, 0.000, 0, 0, 0, 0, '', 'sweep end: back on the leg 7 path'),
('sunken_temple', 7, 46, 'move', 0, -590.800, 81.333, -90.830, 0.000, 0, 0, 0, 0, '', 'approach path'),
('sunken_temple', 7, 47, 'move', 0, -634.400, 81.333, -90.830, 0.000, 0, 0, 0, 0, '', 'approach path'),
('sunken_temple', 7, 48, 'move', 0, -635.467, 80.000, -90.830, 0.000, 0, 0, 0, 0, '', 'approach path'),
('sunken_temple', 7, 49, 'move', 0, -640.000, 64.000, -90.830, 0.000, 0, 0, 0, 0, '', 'approach path'),
('sunken_temple', 7, 50, 'move', 0, -644.533, 45.067, -90.830, 0.000, 0, 0, 0, 0, '', 'approach path'),
('sunken_temple', 7, 51, 'move', 0, -645.067, 42.667, -90.830, 0.000, 0, 0, 0, 0, '', 'approach path'),
('sunken_temple', 7, 52, 'rest', 0, -645.067, 42.667, -90.830, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines 77 yd north of the Shade of Eranikus before his pull (st-full4: 4 deaths at his first pull)'),
('sunken_temple', 7, 53, 'move', 0, -653.434, -6.628, -90.830, 0.000, 0, 0, 0, 0, '', 'approach path'),
('sunken_temple', 7, 54, 'boss', 5709, -659.994, -34.033, -90.752, 0.000, 0, 0, 0, 0, '', 'boss');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('sunken_temple', 7, 54, 0, 5709, -659.994, -34.033, -90.752, 'boss', '');
COMMIT;
