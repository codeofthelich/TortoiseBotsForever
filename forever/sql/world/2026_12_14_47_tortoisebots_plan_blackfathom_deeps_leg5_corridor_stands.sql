-- blackfathom_deeps: map 48, 7 legs, 386 steps, 142 pull groups, 196 unit rows, 8 way-back rows
--
-- bfd-full11-0032 (2026-12-14, level 26, LosPull=1 AutoCc=0 StandPullPreCc=0 StallGuards=1): steps 0-334 were clean (0 deaths,
-- 0 pauses). Global step 335 = leg 5 seq 6 "pull group 2" (4810 20026328 Reaver -793.9 -59.4, 4811 Aquamancer -798.5 -55.0,
-- 4812 Loreseeker -801.9 -59.9; point -798.1 -58.1 -29.6) stood 15.0 yd from group 3 (4811 spawn 20027415 -816.2 -55.4,
-- 4809 20026333, 4811 20027412) and 19.5 yd from the unowned wandering Deep Pool Threshfin 4827 20027411 (-818.6 -54.7,
-- z -38.3, in the pool below): plan_clearance already reported both ("ERROR leg 5 seq 6 pull: the living 4811 20027415 is
-- 15.0 yd ... joins the fight" and "ERROR leg 5 seq 5 pull: the living 4810 20026328 is 14.7 yd" from group 1's Aquamancer at
-- -779.2 -58.7). The fight drew group 3 and the Threshfin: the tank moved to group 3's spot -814.7 -58.2 and died to Aqua
-- Guardian + Reaver + 2 Aquamancers, the mage, priest and hunter died to the Reaver, 2 wipes. The rogue chased the Threshfin
-- into the pool (deep water at -817 -37, -766 -99, -752 -110) and died at -744.2 -107.8 inside an unowned pack no row pulls
-- (4810 20027399 -742.1 -105.5, 4811 20027396 -736.1 -107.2, 4809 20027397 -721.2 -105.6); every revive raised it at
-- -739.3 -107.3 in that pack and it died again (9 rogue deaths -> PAUSE 2/3 "a death loop ... set AiPlayerbot.RunTeleportReturnYd").
-- AiPlayerbot.RunTeleportReturnYd does not help on Forever: forever/src/host/run/TbRunFactsPure.h forces
-- f.teleportReturnYd = 0.0f whatever the conf says.
--
-- The leg 5 fights stay in the dry corridor east of group 2, away from group 3 and the pool edge, and each is a stand pull from
-- a corridor point: group 1 opens from its walk point (5,4) -764.800 -57.800 -29.900, group 2 from the new stand (5,7)
-- -772.000 -58.400 -29.900 (21.9 yd from its Reaver, 44 yd from group 3, 34-37 yd from Threshfins 20027390/20027401), group 3
-- from (5,9) -790.000 -58.400 -29.600 (group 2's cleared spot; 26.4 yd from its nearest 4811, 28.8 yd from Threshfin
-- 20027411, 32.7 yd from 4812 20027413), with a full rest (5,6) at the group 1 stand before group 2. Every old row (5,9)..(5,43)
-- keeps its values and unit rows and moves to (5,11)..(5,45).
--
-- Idempotent: leg 5 seq 5 and up are deleted and written again in one transaction with fixed values; never edit this file once
-- applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` >= 5;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` >= 5;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('blackfathom_deeps', 5, 5, 'pull', 0, -779.200, -58.700, -29.800, 7.000, 0, 0, 8192, 0, '4811', 'stand pull from the corridor: group 1 is 14.7 yd from group 2''s Reaver (bfd-full11-0032 step 335)'),
('blackfathom_deeps', 5, 6, 'rest', 0, -764.800, -57.800, -29.900, 0.000, 0, 0, 1048576, 0, '', 'full rest at the group 1 stand before group 2 (bfd-full11-0032 step 335)'),
('blackfathom_deeps', 5, 7, 'move', 0, -772.000, -58.400, -29.900, 0.000, 0, 0, 0, 0, '', 'stand for pull group 2: 21.9 yd from its Reaver, 44 yd from group 3 and 34-37 yd from Threshfins 20027390/20027401 (bfd-full11-0032 step 335)'),
('blackfathom_deeps', 5, 8, 'pull', 0, -798.100, -58.090, -29.600, 7.000, 0, 0, 8192, 0, '4810,4811,4812', 'stand pull from -772.0 -58.4: the old plain pull drew group 3 (15 yd) and Threshfin 20027411 (19.5 yd) and wiped twice (bfd-full11-0032 step 335)'),
('blackfathom_deeps', 5, 9, 'move', 0, -790.000, -58.400, -29.600, 0.000, 0, 0, 0, 0, '', 'stand for pull group 3 at group 2''s cleared spot: 26.4 yd from its nearest 4811, 28.8 yd from Threshfin 20027411 and 32.7 yd from 4812 20027413 (bfd-full11-0032 step 335)'),
('blackfathom_deeps', 5, 10, 'pull', 0, -819.390, -56.720, -29.630, 5.000, 0, 0, 8192, 0, '4811,4809', 'pull group 3'),
('blackfathom_deeps', 5, 11, 'pull', 0, -820.080, -77.640, -29.630, 7.000, 0, 0, 0, 0, '4812', 'pull group 4'),
('blackfathom_deeps', 5, 12, 'move', 0, -797.600, -107.200, -24.400, 0.000, 0, 0, 0, 0, '', 'pull group 5 approach'),
('blackfathom_deeps', 5, 13, 'pull', 0, -799.320, -108.700, -25.790, 5.000, 0, 0, 0, 0, '4813', 'pull group 5'),
('blackfathom_deeps', 5, 14, 'pull', 0, -815.870, -103.770, -25.730, 8.000, 0, 0, 0, 0, '4813,4814', 'pull group 6'),
('blackfathom_deeps', 5, 15, 'pull', 0, -838.000, -108.300, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 7'),
('blackfathom_deeps', 5, 16, 'rest', 0, -838.000, -106.800, -25.790, 0.000, 0, 0, 1048576, 0, '', 'full rest at the group 8 waiting point before its plain pull: the stand sees no Shadowmage (GM probe; bfd-s15-1755 step 344), so the tank opens from where it has sight'),
('blackfathom_deeps', 5, 17, 'move', 0, -838.000, -106.800, -25.790, 0.000, 0, 0, 0, 0, '', 'waiting point for pull group 8: 1.5 yd north of the group 7 spot, 25.4 yd from the wandering Elementalist 20027423 and 41 yd from the 4813 lane 800274280 (bfd-s15-1755 step 344: it sees no Shadowmage, so the plain pull opens from first sight)'),
('blackfathom_deeps', 5, 18, 'pull', 0, -846.980, -124.270, -25.790, 7.000, 0, 0, 0, 0, '4813', 'pull group 8: plain pull; the group 8 stand has no line of sight to 4813 (GM probe; bfd-s15-1755 step 344), so the tank opens from where it has sight (AiPlayerbot.DungeonRunLosPull)'),
('blackfathom_deeps', 5, 19, 'pull', 0, -848.130, -143.020, -25.830, 7.000, 0, 0, 0, 0, '4813', 'pull group 9'),
('blackfathom_deeps', 5, 20, 'pull', 0, -833.020, -131.740, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 10'),
('blackfathom_deeps', 5, 21, 'pull', 0, -819.480, -132.690, -25.790, 7.000, 0, 0, 0, 0, '4813', 'pull group 11'),
('blackfathom_deeps', 5, 22, 'pull', 0, -805.560, -127.680, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 12'),
('blackfathom_deeps', 5, 23, 'pull', 0, -789.700, -124.660, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 13'),
('blackfathom_deeps', 5, 24, 'pull', 0, -789.710, -140.380, -25.790, 7.000, 0, 0, 0, 0, '4814', 'pull group 14'),
('blackfathom_deeps', 5, 25, 'pull', 0, -784.060, -161.770, -25.870, 7.000, 0, 0, 0, 0, '4813', 'pull group 15'),
('blackfathom_deeps', 5, 26, 'move', 0, -801.600, -182.933, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 27, 'move', 0, -814.133, -197.600, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 28, 'pull', 0, -795.760, -214.790, -25.790, 7.000, 0, 0, 0, 0, '4825', 'pull group 16'),
('blackfathom_deeps', 5, 29, 'pull', 0, -829.360, -219.980, -25.800, 7.000, 0, 0, 0, 0, '4825', 'pull group 17'),
('blackfathom_deeps', 5, 30, 'pull', 0, -797.650, -251.390, -25.790, 7.000, 0, 0, 0, 0, '4825', 'pull group 18'),
('blackfathom_deeps', 5, 31, 'pull', 0, -828.850, -253.040, -26.160, 7.000, 0, 0, 0, 0, '4825', 'pull group 19'),
('blackfathom_deeps', 5, 32, 'move', 0, -822.055, -203.505, -25.554, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 33, 'move', 0, -821.867, -202.133, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 34, 'move', 0, -821.867, -197.600, -25.564, 0.000, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 5, 35, 'boss', 4832, -818.832, -155.576, -25.792, 0.000, 0, 0, 0, 0, '', 'boss'),
('blackfathom_deeps', 5, 36, 'move', 0, -815.500, -158.500, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 37, 'open', 21118, -813.470, -158.535, -24.527, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 38, 'move', 0, -815.500, -170.400, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 39, 'open', 21119, -813.578, -170.461, -24.528, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 40, 'move', 0, -821.900, -170.400, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 41, 'open', 21120, -823.955, -170.407, -24.527, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 42, 'move', 0, -821.900, -158.500, -25.800, 0.000, 0, 0, 0, 0, '', 'stand'),
('blackfathom_deeps', 5, 43, 'open', 21121, -823.880, -158.535, -24.528, 0.000, 0, 0, 0, 0, '', 'open'),
('blackfathom_deeps', 5, 44, 'wait_clear', 0, -818.400, -164.400, -25.900, 55.000, 0, 0, 0, 180, '', 'wait until no hostile: Four Fire of Aku''mai uses spawn 4 waves (3 s after each); TYPE_SHRINE is DONE only when all 4 are lit and every wave mob is dead, and only then (with Kelris DONE) does the Portal of Aku''Mai 21117 open.'),
('blackfathom_deeps', 5, 45, 'wait_object', 21117, -818.361, -200.647, -25.791, 0.000, 0, 1, 0, 60, '', 'wait for object 21117 active: Portal of Aku''Mai opens when Kelris and the shrine event are DONE (instance_blackfathom_deeps.cpp:160-190).');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 5, 5, 0, 4811, -779.196, -58.675, -29.836, 'pack', ''),
('blackfathom_deeps', 5, 8, 0, 4810, -793.893, -59.383, -29.598, 'pack', ''),
('blackfathom_deeps', 5, 8, 1, 4811, -798.480, -54.988, -29.598, 'pack', ''),
('blackfathom_deeps', 5, 8, 2, 4812, -801.936, -59.892, -29.598, 'pack', ''),
('blackfathom_deeps', 5, 10, 0, 4811, -816.204, -55.413, -29.598, 'pack', ''),
('blackfathom_deeps', 5, 10, 1, 4809, -819.742, -60.045, -29.684, 'pack', ''),
('blackfathom_deeps', 5, 10, 2, 4811, -822.218, -54.708, -29.598, 'pack', ''),
('blackfathom_deeps', 5, 11, 0, 4812, -822.119, -79.938, -29.618, 'pack', ''),
('blackfathom_deeps', 5, 11, 1, 4812, -818.036, -75.346, -29.636, 'pack', ''),
('blackfathom_deeps', 5, 13, 0, 4813, -799.320, -108.703, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 14, 0, 4813, -813.087, -99.317, -25.670, 'pack', ''),
('blackfathom_deeps', 5, 14, 1, 4814, -818.654, -108.217, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 15, 0, 4814, -837.999, -108.302, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 18, 0, 4813, -846.982, -124.266, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 19, 0, 4813, -847.311, -139.714, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 19, 1, 4813, -848.939, -146.323, -25.870, 'pack', ''),
('blackfathom_deeps', 5, 19, 2, 4813, -848.900, -146.300, -25.900, 'patrol', ''),
('blackfathom_deeps', 5, 20, 0, 4814, -833.015, -131.745, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 21, 0, 4813, -819.479, -132.687, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 22, 0, 4814, -805.562, -127.678, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 23, 0, 4814, -789.697, -124.658, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 24, 0, 4814, -789.710, -140.375, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 25, 0, 4813, -784.056, -161.775, -25.870, 'pack', ''),
('blackfathom_deeps', 5, 28, 0, 4825, -795.763, -214.792, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 29, 0, 4825, -829.360, -219.978, -25.799, 'pack', ''),
('blackfathom_deeps', 5, 30, 0, 4825, -797.647, -251.394, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 31, 0, 4825, -828.847, -253.035, -26.159, 'pack', ''),
('blackfathom_deeps', 5, 35, 0, 4832, -818.832, -155.576, -25.792, 'boss', '');
COMMIT;
