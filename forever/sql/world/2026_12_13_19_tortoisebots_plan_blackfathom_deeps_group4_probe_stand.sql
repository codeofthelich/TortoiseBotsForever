-- blackfathom_deeps: map 48, 7 legs, 383 steps, 142 pull groups, 196 unit rows, 8 way-back rows
--
-- bfd-s14-1456 segment run (2026-12-13, level 26, AutoCc=0 StandPullPreCc=0 StallGuards=1, steps 269-380): group 5 died at
-- step 285. At step 287 = leg 4 seq 13 (the group 4 stand pull) the tank stood at the r13 stand -741.128 -43.129 -29.882 and
-- its real z read -33.0, in a dip below the walk line: every wait note read the patroller 4810 "out of sight" (35.0-59.4 yd)
-- and "stand pull: patroller 4810 0x2f never came into shot (28.5 yd) after 164 s [patrol wait 164 s (2 x lap 65 s)]" paused
-- three times (one resume guard pause between), 0 deaths.
--
-- Cause: a GM line-of-sight probe measured candidate stands against the lane in the map's spawn list (L0 -754.31 -58.17,
-- L1 -758.0 -58.15, L2 -762.0 -58.1): the r13 stand sees L0 only (18.5 yd, los 1), not L1/L2 (21.1 / 24.2 yd, los 0). The shot
-- needs los and 28.5 yd (runtime/DungeonRunPolicy.h inShotOf).
-- Probe row for the picked stand: -743.5 -52.0 -29.9 -> L0 los 1 at 10.9 yd, L1 los 1 at 14.3 yd, L2 los 1 at 18.0 yd (L3 los 1
-- at 23.7 yd; repeatable at z -28.4 and -31.5, and 0 away from this point).
--
-- Group 0 of leg 5 stands 10.6 yd from the patroller's east turn, so a shot at the patroller brings it along: leg 4 seq 13
-- becomes the probed stand, seq 14 the stand pull of group 0 from it (group 0 21.5 / 23.0 yd away, the 21.5 yd unit in sight),
-- seq 15 the same point once more because a stand pull takes the plain move right before it, seq 16 the stand pull of group 4
-- at its old point; leg 5 seq 4 becomes the plain walk row it pulled at. Every other step and unit row keeps its values and
-- moves up by two steps.
--
-- Idempotent: leg 4 seq 13-55 and leg 5 seq 4 are deleted and written again in one transaction with fixed values; never edit
-- this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` BETWEEN 13 AND 55;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` BETWEEN 13 AND 55;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 4;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 4;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('blackfathom_deeps', 4, 13, 'move', 0, -743.500, -52.000, -29.900, 0, 0, 0, 0, 0, '', 'stand for group 0 and group 4 on the probed point that sees the corridor: the r13 stand sat in a dip at z -33 with no sight of the lane (bfd-s14-1456 step 287)'),
('blackfathom_deeps', 4, 14, 'pull', 0, -764.810, -57.770, -29.930, 7.000, 0, 0, 8192, 0, '4809,4810', 'pull group 0 first from the stand: it stands 11 yd from the patroller''s east turn and joined every shot at it (bfd-s14-1456)'),
('blackfathom_deeps', 4, 15, 'move', 0, -743.500, -52.000, -29.900, 0, 0, 0, 0, 0, '', 'stay at the stand for group 4: a stand pull takes the plain move right before it (bfd-s14-1456)'),
('blackfathom_deeps', 4, 16, 'pull', 0, -754.310, -58.170, -29.930, 7.000, 0, 0, 8192, 0, '4810', 'pull group 4 from the probed stand: its 4810 walks the corridor west and back every 65 s (stand pull; bfd-s14-1456)'),
('blackfathom_deeps', 4, 17, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'stay on the north ledge (pool group 6 left alone; bfd-s11b-0551)'),
('blackfathom_deeps', 4, 18, 'pull', 0, -694.210, -38.780, -29.950, 10.000, 0, 0, 0, 0, '4809,4811,4812', 'pull group 8'),
('blackfathom_deeps', 4, 19, 'move', 0, -710.933, -0.533, -31.431, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 20, 'move', 0, -719.467, 8.000, -28.231, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 21, 'move', 0, -721.867, 18.400, -28.764, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 22, 'move', 0, -722.400, 22.667, -29.831, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 23, 'move', 0, -717.067, 27.467, -29.831, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 24, 'move', 0, -714.133, 28.533, -29.831, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 25, 'move', 0, -705.333, 28.000, -28.231, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 26, 'move', 0, -697.867, 26.667, -29.831, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 27, 'move', 0, -684.000, 21.333, -29.298, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 28, 'move', 0, -678.400, 17.067, -27.698, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 29, 'pull', 0, -657.650, -13.960, -18.220, 7.000, 0, 0, 0, 0, '4807', 'pull group 10'),
('blackfathom_deeps', 4, 30, 'pull', 0, -669.280, 7.400, -24.090, 7.000, 0, 0, 0, 0, '4805,4799', 'pull group 11'),
('blackfathom_deeps', 4, 31, 'pull', 0, -692.630, 26.370, -30.750, 7.000, 0, 0, 0, 0, '4799', 'pull group 12'),
('blackfathom_deeps', 4, 32, 'pull', 0, -716.730, 41.470, -29.890, 7.000, 0, 0, 0, 0, '4807,4798', 'pull group 13'),
('blackfathom_deeps', 4, 33, 'move', 0, -709.867, 0.000, -31.431, 0, 0, 0, 0, 0, '', 'ledge (group 14/15 pulled at seq 10/11)'),
('blackfathom_deeps', 4, 34, 'move', 0, -709.867, 0.000, -31.431, 0, 0, 0, 0, 0, '', 'ledge (group 14/15 pulled at seq 10/11)'),
('blackfathom_deeps', 4, 35, 'pull', 0, -720.210, -29.210, -37.650, 7.000, 0, 0, 0, 0, '4810', 'pull group 16'),
('blackfathom_deeps', 4, 36, 'move', 0, -709.867, 0.000, -31.431, 0, 0, 0, 0, 0, '', 'approach path'),
('blackfathom_deeps', 4, 37, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'back to the mid pool along the ledge rows the party came up by (leg 4 seq 6)'),
('blackfathom_deeps', 4, 38, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 39, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 40, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 41, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 42, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 43, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 44, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 45, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 46, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 47, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 48, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 49, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 50, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 51, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 52, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 53, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'wait on the north ledge, 43 yd from the wandering Threshfin 20026314 (bfd-full6-1615)'),
('blackfathom_deeps', 4, 54, 'move', 0, -707.733, -35.200, -29.831, 0, 0, 0, 0, 0, '', 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)'),
('blackfathom_deeps', 4, 55, 'move', 0, -709.867, 0.000, -31.431, 0, 0, 0, 0, 0, '', 'Old Serra''kis left alone (pool floor, out of reach from the surface; bfd-full5-0835)'),
('blackfathom_deeps', 5, 4, 'move', 0, -764.810, -57.770, -29.930, 0, 0, 0, 0, 0, '', 'walk on: group 0 is pulled from the corridor stand before the patroller (bfd-s14-1456)');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 4, 14, 0, 4809, -764.830, -60.596, -29.930, 'pack', ''),
('blackfathom_deeps', 4, 14, 1, 4810, -764.787, -54.935, -29.930, 'pack', ''),
('blackfathom_deeps', 4, 16, 0, 4810, -754.310, -58.169, -29.930, 'pack', ''),
('blackfathom_deeps', 4, 18, 0, 4809, -692.671, -45.752, -29.951, 'pack', ''),
('blackfathom_deeps', 4, 18, 1, 4811, -695.441, -40.507, -29.953, 'pack', ''),
('blackfathom_deeps', 4, 18, 2, 4812, -694.532, -30.073, -29.950, 'pack', ''),
('blackfathom_deeps', 4, 29, 0, 4807, -657.648, -13.964, -18.217, 'pack', ''),
('blackfathom_deeps', 4, 30, 0, 4805, -666.418, 5.958, -22.905, 'pack', ''),
('blackfathom_deeps', 4, 30, 1, 4799, -672.137, 8.849, -25.275, 'pack', ''),
('blackfathom_deeps', 4, 31, 0, 4799, -688.951, 24.072, -30.632, 'pack', ''),
('blackfathom_deeps', 4, 31, 1, 4799, -696.314, 28.661, -30.867, 'pack', ''),
('blackfathom_deeps', 4, 32, 0, 4807, -713.285, 42.762, -29.930, 'pack', ''),
('blackfathom_deeps', 4, 32, 1, 4798, -720.185, 40.176, -29.851, 'pack', ''),
('blackfathom_deeps', 4, 32, 2, 4798, -718.900, 35.100, -30.400, 'patrol', ''),
('blackfathom_deeps', 4, 35, 0, 4810, -722.105, -27.426, -37.650, 'pack', ''),
('blackfathom_deeps', 4, 35, 1, 4810, -718.320, -30.989, -37.650, 'pack', '');
COMMIT;
