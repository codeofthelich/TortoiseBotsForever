-- blackfathom_deeps: map 48, 7 legs, 388 steps, 142 pull groups, 196 unit rows, 8 way-back rows
--
-- bfd-full12-0451 (2026-12-14, level 26, LosPull=1 AutoCc=0 StandPullPreCc=0 StallGuards=1): the plan was DONE 386/386 and every
-- boss died, but the run FAILED on 9 member deaths (the tank twice) and 1 wipe. The deaths were not at the group 8 pull: global
-- step 344 = leg 5 seq 15 "pull group 7", one Twilight Elementalist 4814 spawn 20027421 at -838.0 -108.3 -25.8 (a plain pull,
-- flags 0). The run paused there ("pause step=344 leg=5 unit=4814 ... step 345 (-838.0 -108.3 -25.8)"). Pulled from its own spot,
-- the fight drew group 8's Shadowmage 4813 20027427 (-847.0 -124.3, 18.3 yd), group 9's 4813 20027425 (-847.3 -139.7) with its
-- Voidwalker Minion 8996, and the wandering Elementalist 4814 20027423 (movetype 1, -833.0 -131.7, 24.0 yd). Two Elementalists
-- (20027421 and 20027423) killed members: the tank was dragged south to -841.9 -124.5 and died to the Voidwalker at -841.1 -125.2,
-- and the rest died to the Elementalists between -830 -113 and -845 -142. After the back-off pause and the resume the party wiped
-- and returned to step 339; it then ran clean to the end. The bfd-s16 segment passed this row with 0 deaths before, so the row is
-- variance with the wanderer's position, not a solved row.
--
-- The group 7 fight now happens at a stand on the corridor line the party already walks, between the group 6 spot and the group 7
-- spot: the Elementalist walks to the party, and the stand keeps 28+ yd from every living on-floor unit. A full rest (5,15) sits
-- at the group 6 spot (cleared at (5,14)), (5,16) is the plain move stand -822.000 -105.000 -25.760 (16.3 yd from the
-- Elementalist 20027421; 27.8 yd from 4813 20027420, 28.0 yd from the 4814 20027422, 28.9 yd from the wandering 4814 20027423 and
-- 31.6 yd from the 4813 20027427), and (5,17) is group 7's pull row, now a stand pull (flags 8192) from that move. Groups 4, 5 and
-- 6 (the 4813/4814 spawns 20027408/13, 20027403 and 20027409/10) are dead by then; the Threshfins and the 4823 below are 11+ yd
-- lower, on the pool floor. Kill-first already lists 4813 (ai_dungeon_plan kill_first '4809,4813'), so no tactic changes. Every old
-- row (5,16)..(5,45) and its unit rows keep their values and move to (5,18)..(5,47); the group 8 rest and plain pull keep their
-- points at (5,18)..(5,20). Leg 6 is untouched.
--
-- Idempotent: leg 5 seq 15 and up are deleted and written again in one transaction with fixed values; never edit this file once
-- applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` >= 15;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` >= 15;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('blackfathom_deeps', 5, 15, 'rest', 0, -815.870, -103.770, -25.730, 0.000, 0, 0, 1048576, 0, '', 'full rest at the group 6 spot before group 7''s stand pull (bfd-full12-0451 step 344)'),
('blackfathom_deeps', 5, 16, 'move', 0, -822.000, -105.000, -25.760, 0.000, 0, 0, 0, 0, '', 'stand for pull group 7 on the group 6 -> group 7 corridor line: 16.3 yd from its Elementalist 20027421 and 27.8-31.6 yd from the living 4813/4814 spawns (bfd-full12-0451 step 344)'),
('blackfathom_deeps', 5, 17, 'pull', 0, -838.000, -108.300, -25.790, 7.000, 0, 0, 8192, 0, '4814', 'stand pull from -822.0 -105.0: the plain pull drew Shadowmages 20027427 (18.3 yd) and 20027425 with a Voidwalker and the wandering Elementalist 20027423 and killed the tank (bfd-full12-0451 step 344)'),
('blackfathom_deeps', 5, 18, 'rest', 0, -838.000, -106.800, -25.790, 0.000, 0, 0, 1048576, 0, '', 'full rest at the group 8 waiting point before its plain pull: the stand sees no Shadowmage (GM probe; bfd-s15-1755 step 344), so the tank opens from where it has sight'),
('blackfathom_deeps', 5, 19, 'move', 0, -838.000, -106.800, -25.790, 0.000, 0, 0, 0, 0, '', 'waiting point for pull group 8: 1.5 yd north of the group 7 spot, 25.4 yd from the wandering Elementalist 20027423 and 41 yd from the 4813 lane 800274280 (bfd-s15-1755 step 344: it sees no Shadowmage, so the plain pull opens from first sight)'),
('blackfathom_deeps', 5, 20, 'pull', 0, -846.980, -124.270, -25.790, 7.000, 0, 0, 0, 0, '4813', 'pull group 8: plain pull; the group 8 stand has no line of sight to 4813 (GM probe; bfd-s15-1755 step 344), so the tank opens from where it has sight (AiPlayerbot.DungeonRunLosPull)'),
('blackfathom_deeps', 5, 21, 'pull', 0, -848.130, -143.020, -25.830, 7.000, 0, 0, 0, 0, '4813', 'pull group 9'),
('blackfathom_deeps', 5, 22, 'pull', 0, -833.020, -131.740, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 10'),
('blackfathom_deeps', 5, 23, 'pull', 0, -819.480, -132.690, -25.790, 7.000, 0, 0, 0, 0, '4813', 'pull group 11'),
('blackfathom_deeps', 5, 24, 'pull', 0, -805.560, -127.680, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 12'),
('blackfathom_deeps', 5, 25, 'pull', 0, -789.700, -124.660, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 13'),
('blackfathom_deeps', 5, 26, 'pull', 0, -789.710, -140.380, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 14'),
('blackfathom_deeps', 5, 27, 'pull', 0, -784.060, -161.770, -25.870, 7.000, 0, 0, 0, 0, '4813', 'pull group 15'),
('blackfathom_deeps', 5, 28, 'move', 0, -801.600, -182.933, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 29, 'move', 0, -814.133, -197.600, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 30, 'pull', 0, -795.760, -214.790, -25.790, 7.000, 0, 0, 0, 0, '4825', 'pull group 16'),
('blackfathom_deeps', 5, 31, 'pull', 0, -829.360, -219.980, -25.800, 7.000, 0, 0, 0, 0, '4825', 'pull group 17'),
('blackfathom_deeps', 5, 32, 'pull', 0, -797.650, -251.390, -25.790, 7.000, 0, 0, 0, 0, '4825', 'pull group 18'),
('blackfathom_deeps', 5, 33, 'pull', 0, -828.850, -253.040, -26.160, 7.000, 0, 0, 0, 0, '4825', 'pull group 19'),
('blackfathom_deeps', 5, 34, 'move', 0, -822.055, -203.505, -25.554, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 35, 'move', 0, -821.867, -202.133, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 36, 'move', 0, -821.867, -197.600, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 37, 'boss', 4832, -818.832, -155.576, -25.792, 0.000, 0, 0, 0, 0, '', 'boss'),
('blackfathom_deeps', 5, 38, 'move', 0, -815.500, -158.500, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 39, 'open', 21118, -813.470, -158.535, -24.527, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 40, 'move', 0, -815.500, -170.400, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 41, 'open', 21119, -813.578, -170.461, -24.528, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 42, 'move', 0, -821.900, -170.400, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 43, 'open', 21120, -823.955, -170.407, -24.527, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 44, 'move', 0, -821.900, -158.500, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 45, 'open', 21121, -823.880, -158.535, -24.528, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 46, 'wait_clear', 0, -818.400, -164.400, -25.900, 55.000, 0, 0, 0, 180, '', 'wait until no hostile: Four Fire of Aku''mai uses spawn 4 waves (3 s after each); TYPE_SHRINE is DONE only when all 4 are lit and every wave mob is dead, and only then (with Kelris DONE) does the Portal of Aku''Mai 21117 open.'),
('blackfathom_deeps', 5, 47, 'wait_object', 21117, -818.361, -200.647, -25.791, 0.000, 0, 1, 0, 60, '', 'wait for object 21117 active: Portal of Aku''Mai opens when Kelris and the shrine event are DONE (instance_blackfathom_deeps.cpp:160-190).');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 5, 17, 0, 4814, -837.999, -108.302, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 20, 0, 4813, -846.982, -124.266, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 21, 0, 4813, -847.311, -139.714, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 21, 1, 4813, -848.939, -146.323, -25.870, 'pack', ''),
('blackfathom_deeps', 5, 21, 2, 4813, -848.900, -146.300, -25.900, 'patrol', ''),
('blackfathom_deeps', 5, 22, 0, 4814, -833.015, -131.745, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 23, 0, 4813, -819.479, -132.687, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 24, 0, 4814, -805.562, -127.678, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 25, 0, 4814, -789.697, -124.658, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 26, 0, 4814, -789.710, -140.375, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 27, 0, 4813, -784.056, -161.775, -25.870, 'pack', ''),
('blackfathom_deeps', 5, 30, 0, 4825, -795.763, -214.792, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 31, 0, 4825, -829.360, -219.978, -25.799, 'pack', ''),
('blackfathom_deeps', 5, 32, 0, 4825, -797.647, -251.394, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 33, 0, 4825, -828.847, -253.035, -26.159, 'pack', ''),
('blackfathom_deeps', 5, 37, 0, 4832, -818.832, -155.576, -25.792, 'boss', '');
COMMIT;
