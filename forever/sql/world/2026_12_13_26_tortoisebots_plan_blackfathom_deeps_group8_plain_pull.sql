-- blackfathom_deeps: map 48, 7 legs, 384 steps, 142 pull groups, 196 unit rows, 8 way-back rows
--
-- bfd-s15-1755 segment run (2026-12-13, level 26, AutoCc=0 StandPullPreCc=0 StallGuards=1, steps 269-383): PLAN DONE 383/383
-- (Aku'mai and Kelris dead), 0 deaths, 0 wipes, one pause at global step 344 = leg 5 seq 15, the group 8 stand pull (4813 20027427
-- at -846.982 -124.266) from the leg 5 seq 14 stand -838.000 -106.800 -25.790: "stand -838.0 -106.8 -25.8 has no line of sight to
-- 4813 0x55 (16.6 yd): the tank's first point with a line of sight is 14.1 yd off the stand, more than 8.0 yd" (the
-- runtime/DungeonRunPolicy.h step-off read). One resume opened the pull and nobody died. A GM line-of-sight probe measured every
-- candidate stand and found none that sees the Shadowmage's spawn 20027427, so no stand can make a stand pull of group 8 work.
--
-- The stand stays as the party's waiting point and the group 8 pull becomes a plain pull (flags 0, param 0): with
-- AiPlayerbot.DungeonRunLosPull=1 the tank opens from where it has line of sight and the Shadowmage walks into the party's sight. A
-- full rest row (kind rest, flag 1048576) sits before the stand, so the party rests to the full lines before the pull. The rest row
-- takes leg 5 seq 14 and the stand and every row after it move one seq up (the stand is seq 15, the group 8 pull seq 16).
--
-- Idempotent: leg 5 seq 14 and up are deleted and written again in one transaction with fixed values; never edit this file once
-- applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` >= 14;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` >= 14;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('blackfathom_deeps', 5, 14, 'rest', 0, -838.000, -106.800, -25.790, 0.000, 0, 0, 1048576, 0, '', 'full rest at the group 8 waiting point before its plain pull: the stand sees no Shadowmage (GM probe; bfd-s15-1755 step 344), so the tank opens from where it has sight'),
('blackfathom_deeps', 5, 15, 'move', 0, -838.000, -106.800, -25.790, 0, 0, 0, 0, 0, '', 'waiting point for pull group 8: 1.5 yd north of the group 7 spot, 25.4 yd from the wandering Elementalist 20027423 and 41 yd from the 4813 lane 800274280 (bfd-s15-1755 step 344: it sees no Shadowmage, so the plain pull opens from first sight)'),
('blackfathom_deeps', 5, 16, 'pull', 0, -846.980, -124.270, -25.790, 7.000, 0, 0, 0, 0, '4813', 'pull group 8: plain pull; the group 8 stand has no line of sight to 4813 (GM probe; bfd-s15-1755 step 344), so the tank opens from where it has sight (AiPlayerbot.DungeonRunLosPull)'),
('blackfathom_deeps', 5, 17, 'pull', 0, -848.130, -143.020, -25.830, 7.000, 0, 0, 0, 0, '4813', 'pull group 9'),
('blackfathom_deeps', 5, 18, 'pull', 0, -833.020, -131.740, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 10'),
('blackfathom_deeps', 5, 19, 'pull', 0, -819.480, -132.690, -25.790, 7.000, 0, 0, 0, 0, '4813', 'pull group 11'),
('blackfathom_deeps', 5, 20, 'pull', 0, -805.560, -127.680, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 12'),
('blackfathom_deeps', 5, 21, 'pull', 0, -789.700, -124.660, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 13'),
('blackfathom_deeps', 5, 22, 'pull', 0, -789.710, -140.380, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 14'),
('blackfathom_deeps', 5, 23, 'pull', 0, -784.060, -161.770, -25.870, 7.000, 0, 0, 0, 0, '4813', 'pull group 15'),
('blackfathom_deeps', 5, 24, 'move', 0, -801.600, -182.933, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 25, 'move', 0, -814.133, -197.600, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 26, 'pull', 0, -795.760, -214.790, -25.790, 7.000, 0, 0, 0, 0, '4825', 'pull group 16'),
('blackfathom_deeps', 5, 27, 'pull', 0, -829.360, -219.980, -25.800, 7.000, 0, 0, 0, 0, '4825', 'pull group 17'),
('blackfathom_deeps', 5, 28, 'pull', 0, -797.650, -251.390, -25.790, 7.000, 0, 0, 0, 0, '4825', 'pull group 18'),
('blackfathom_deeps', 5, 29, 'pull', 0, -828.850, -253.040, -26.160, 7.000, 0, 0, 0, 0, '4825', 'pull group 19'),
('blackfathom_deeps', 5, 30, 'move', 0, -822.055, -203.505, -25.554, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 31, 'move', 0, -821.867, -202.133, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 32, 'move', 0, -821.867, -197.600, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 33, 'boss', 4832, -818.832, -155.576, -25.792, 0.000, 0, 0, 0, 0, '', 'boss'),
('blackfathom_deeps', 5, 34, 'move', 0, -815.500, -158.500, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 35, 'open', 21118, -813.470, -158.535, -24.527, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 36, 'move', 0, -815.500, -170.400, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 37, 'open', 21119, -813.578, -170.461, -24.528, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 38, 'move', 0, -821.900, -170.400, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 39, 'open', 21120, -823.955, -170.407, -24.527, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 40, 'move', 0, -821.900, -158.500, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 41, 'open', 21121, -823.880, -158.535, -24.528, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 42, 'wait_clear', 0, -818.400, -164.400, -25.900, 55.000, 0, 0, 0, 180, '', 'wait until no hostile: Four Fire of Aku''mai uses spawn 4 waves (3 s after each); TYPE_SHRINE is DONE only when all 4 are lit and every wave mob is dead, and only then (with Kelris DONE) does the Portal of Aku''Mai 21117 open.'),
('blackfathom_deeps', 5, 43, 'wait_object', 21117, -818.361, -200.647, -25.791, 0.000, 0, 1, 0, 60, '', 'wait for object 21117 active: Portal of Aku''Mai opens when Kelris and the shrine event are DONE (instance_blackfathom_deeps.cpp:160-190).');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 5, 16, 0, 4813, -846.982, -124.266, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 17, 0, 4813, -847.311, -139.714, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 17, 1, 4813, -848.939, -146.323, -25.870, 'pack', ''),
('blackfathom_deeps', 5, 17, 2, 4813, -848.900, -146.300, -25.900, 'patrol', ''),
('blackfathom_deeps', 5, 18, 0, 4814, -833.015, -131.745, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 19, 0, 4813, -819.479, -132.687, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 20, 0, 4814, -805.562, -127.678, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 21, 0, 4814, -789.697, -124.658, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 22, 0, 4814, -789.710, -140.375, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 23, 0, 4813, -784.056, -161.775, -25.870, 'pack', ''),
('blackfathom_deeps', 5, 26, 0, 4825, -795.763, -214.792, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 27, 0, 4825, -829.360, -219.978, -25.799, 'pack', ''),
('blackfathom_deeps', 5, 28, 0, 4825, -797.647, -251.394, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 29, 0, 4825, -828.847, -253.035, -26.159, 'pack', ''),
('blackfathom_deeps', 5, 33, 0, 4832, -818.832, -155.576, -25.792, 'boss', '');
COMMIT;
