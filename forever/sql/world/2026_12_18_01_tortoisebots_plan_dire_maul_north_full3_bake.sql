-- dire_maul_north: map 429, 5 legs, 194 steps, 74 pull groups, 236 unit rows
--
-- Dire Maul North: bake the full run 3 copy B live edits into the plan branch (TBF #1265, 2026-12-18).
-- One migration with the end state of the live edits applied in this order on the live plan:
--   dmn-r12.sql, dmn-r14b.sql, dmn-r15.sql, dmn-r16.sql, dmn-r17.sql,
--   dmn-r18-varb-1218.sql, dmn-r18-step91-1218.sql, dmn-r18-step102-1218.sql,
--   dmn-r19-varb-1218.sql, dmn-r20-vara-1218.sql, dmn-r21-vara-1218.sql,
--   dmn-r22-1218.sql, then dmn-full3-b-1218-1842-fix2.sql.
-- End state (full run 3 copy B): 194 steps, 236 unit rows, 74 pull rows; (1,27) = x 393.103
-- y 296.272 z 11.203, param 10, flags 754982912 (body pull + way clearance 10 yd); and
-- ai_boss_tactic map 429 has the Gordok Warlock 11448 kill_first row.
-- dmn-r12 rewrites legs 1 and 3 whole; dmn-r14b rewrites leg 1 seq 47-52; dmn-r15 rewrites leg 2
-- seq 8-10; the later files update rows in place (r18-step91's flags guard is keyed on flags = 16785408,
-- the value dmn-r12 writes for (1,24)). One transaction, idempotent.
START TRANSACTION;
-- from dmn-r12.sql
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 3;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 3;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 0, 'move', 0, 426.667, 0.0, -22.651, 0.0, 0, 0, 0, 0, '', 'path', 0),
('dire_maul_north', 1, 1, 'move', 0, 456.267, 10.933, -3.695, 0.0, 0, 0, 0, 0, '', 'path', 0),
('dire_maul_north', 1, 2, 'move', 0, 456.267, 11.733, -3.695, 0.0, 0, 0, 0, 0, '', 'path', 0),
('dire_maul_north', 1, 3, 'move', 0, 453.809, 61.649, -2.159, 0.0, 0, 0, 0, 0, '', 'path', 0),
('dire_maul_north', 1, 4, 'move', 0, 452.0, 98.4, -1.029, 0.0, 0, 0, 0, 0, '', 'path', 0),
('dire_maul_north', 1, 5, 'move', 0, 439.642, 134.562, -2.499, 0.0, 0, 0, 0, 0, '', 'to', 0),
('dire_maul_north', 1, 6, 'pull', 0, 444.86, 134.3, -2.5, 6.22, 0, 0, 0, 0, '11441', 'pull group 0', 0),
('dire_maul_north', 1, 7, 'move', 0, 458.133, 152.8, 4.038, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 8, 'move', 0, 460.8, 156.0, 4.038, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 9, 'pull', 0, 483.84, 175.7, 2.94, 6.31, 0, 0, 0, 0, '11441,11444', 'pull group 1', 0),
('dire_maul_north', 1, 10, 'pull', 0, 478.28, 192.7, 2.94, 7.51, 0, 0, 0, 0, '11441,11444', 'pull group 2', 0),
('dire_maul_north', 1, 11, 'pull', 0, 476.12, 262.29, 4.32, 19.52, 0, 0, 0, 0, '13160', 'pull group 3', 0),
('dire_maul_north', 1, 12, 'pull', 0, 476.88, 299.92, 2.85, 18.36, 0, 0, 0, 0, '13160', 'pull group 4', 0),
('dire_maul_north', 1, 13, 'pull', 0, 477.83, 340.6, 2.85, 8.84, 0, 0, 0, 0, '13036,11444', 'pull group 5', 0),
('dire_maul_north', 1, 14, 'move', 0, 480.0, 322.0, 2.97, 0, 0, 0, 0, 0, '', 'stand F for Guard Fengus: 20.7 yd from the east turn 470.6 340.4 of his lane 800843790, 41.7+ yd from group 6 (dmn-full2-1009)', 0),
('dire_maul_north', 1, 15, 'pull', 0, 470.633, 340.428, 2.852, 5, 0, 30, 16785408, 0, '14321', 'Guard Fengus before groups 6 and 7: his lane 800843790 runs through both; stand pull from seq 14 at his east turn (dmn-full2-1009)', 0),
('dire_maul_north', 1, 16, 'pull', 0, 444.62, 353.23, 3.38, 13.21, 0, 0, 0, 0, '11441,13036', 'pull group 6', 0),
('dire_maul_north', 1, 17, 'pull', 0, 405.93, 333.93, 2.87, 8.86, 0, 0, 0, 0, '11441,13036', 'pull group 7', 0),
('dire_maul_north', 1, 18, 'move', 0, 414.0, 336.5, 2.97, 0, 0, 0, 0, 0, '', 'stand for the ramp Mage-Lord 20201698', 0),
('dire_maul_north', 1, 19, 'pull', 0, 386.508, 335.908, 4.06, 5, 0, 30, 16785408, 0, '11444', 'the ramp Mage-Lord 20201698 (lane 802016980, 6.5 yd from the ramp walk; its group-5 patrol row never held): stand pull from seq 18 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 20, 'rest', 0, 414.0, 336.5, 2.97, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before the ramp Brutes', 0),
('dire_maul_north', 1, 21, 'move', 0, 393.6, 336.533, 2.971, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 22, 'move', 0, 393.067, 336.0, 2.971, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 23, 'move', 0, 393.3, 324.0, 8.17, 0, 0, 0, 0, 0, '', 'ramp stand for the Brute 20134835: 19.2 yd from its lane 801348350 and in sight of its node 388.7 305.2 (dmn-r13a-0713 LOS); 25.8+ yd from the other edge lanes', 0),
('dire_maul_north', 1, 24, 'pull', 0, 390.459, 305.043, 11.212, 5, 0, 30, 16785408, 0, '11441', 'ledge-edge Brute 20134835 (lane 801348350, 10.7 yd from the ramp top); stand pull from seq 23 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 25, 'rest', 0, 393.3, 324.0, 8.17, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at S2b before the two edge Brutes 20201615/20201617, pulled before the formation since dmn-g1le-1332; 25.8+ yd from every live edge lap', 0),
('dire_maul_north', 1, 26, 'move', 0, 393.6, 315.467, 11.238, 0, 0, 0, 0, 0, '', 'ramp top stand R for the edge Brutes 20201615/20201617: ledge level, sight of the y 296 edge, 19.2/18.6 yd from their lanes (dmn-full2-1009)', 0),
('dire_maul_north', 1, 27, 'pull', 0, 393.103, 296.272, 11.203, 5, 0, 30, 83894272, 0, '11441', 'the east edge Brute 20201617 (lane 802016170) alone: stand pull from seq 26, fight back at S2b; its west twin 20201615 has its own row (seq 31): one row per lap, so a kill no longer leaves the row waiting out the 180 s stall on the other (dmn-full...', 0),
('dire_maul_north', 1, 28, 'move', 0, 393.3, 324.0, 8.17, 0, 0, 0, 0, 0, '', 'back down to S2b for the rest (T is 21.9-23.8 yd from three live edge laps)', 0),
('dire_maul_north', 1, 29, 'rest', 0, 393.3, 324.0, 8.17, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at S2b before the west edge Brute 20201615 (dmn-r11)', 0),
('dire_maul_north', 1, 30, 'move', 0, 393.333, 320.0, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand T for the west edge Brute 20201615: 23.7 yd from its lane 802016150, in sight of the y 296-298 edge (dmn-r11)', 0),
('dire_maul_north', 1, 31, 'pull', 0, 393.103, 296.272, 11.203, 5, 0, 30, 83894272, 0, '11441', 'the west edge Brute 20201615 (lane 802016150) alone: stand pull from seq 30 (T), fight back at S2b (seq 29); before the formation, whose fight the edge Brutes joined (dmn-g1le-1332); a dead one is passed (dmn-r11)', 0),
('dire_maul_north', 1, 32, 'move', 0, 393.3, 324.0, 8.17, 0, 0, 0, 0, 0, '', 'back down to S2b for the rest (T is 21.9-23.8 yd from three live edge laps)', 0),
('dire_maul_north', 1, 33, 'rest', 0, 393.3, 324.0, 8.17, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at S2b before the Brute 20134821 and its two Mage-Lords (both edge Brutes dead)', 0),
('dire_maul_north', 1, 34, 'move', 0, 393.333, 320.0, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand T for the Brute 20134821 formation: 21.8 yd from its lane 801348210 (dmn-r11)', 0),
('dire_maul_north', 1, 35, 'pull', 0, 393.205, 298.152, 11.209, 5, 0, 30, 83894272, 0, '11441,11444', 'ledge-edge Brute 20134821 (lane 801348210) and the Mage-Lords 20134841/20134842 of its formation: stand pull from seq 34 (T), fight back at S2b (seq 33), the last edge patrol (dmn-r11)', 0),
('dire_maul_north', 1, 36, 'rest', 0, 393.333, 320.0, 9.905, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before group 8 (four ledge-edge Brutes dead)', 0),
('dire_maul_north', 1, 37, 'move', 0, 393.333, 320.0, 9.905, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 38, 'move', 0, 393.6, 315.467, 11.238, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 39, 'move', 0, 420.0, 322.0, 15.238, 0, 0, 0, 0, 0, '', 'pull group 8 stand: 25.2 yd from its pack, every courtyard lane dead (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 40, 'pull', 0, 442.33, 303.07, 11.2, 16.38, 0, 30, 8192, 0, '11441,13036', 'pull group 8; stand pull from seq 34 (all four ledge-edge Brutes dead)', 0),
('dire_maul_north', 1, 41, 'move', 0, 423.467, 280.533, 11.238, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 42, 'move', 0, 422.133, 277.333, 13.105, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 43, 'pull', 0, 412.0, 245.51, 11.21, 6, 0, 0, 0, 0, '11441', 'pull group 9', 0),
('dire_maul_north', 1, 44, 'move', 0, 384.0, 256.0, 11.505, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 45, 'pull', 0, 357.22, 267.02, 11.2, 6, 0, 0, 0, 0, '11441', 'pull group 10', 0),
('dire_maul_north', 1, 46, 'pull', 0, 327.38, 299.49, 11.26, 12.1, 0, 0, 0, 0, '11444,11441', 'pull group 12', 0),
('dire_maul_north', 1, 47, 'rest', 0, 349.0, 246.0, 11.4, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at stand A before pull group 13a (dmn-full3-1752: group 12 left the party at 32 %, the four-elite group 13 then wiped it)', 0),
('dire_maul_north', 1, 48, 'move', 0, 349.0, 246.0, 11.4, 0, 0, 0, 0, 0, '', 'pull group 13a stand A: 27.0 yd from the Brute 20134816, 27.4 from the Mage-Lord 20134860, 39.0+ from the 13b pair (dmn-r11)', 0),
('dire_maul_north', 1, 49, 'pull', 0, 346.84, 219.45, 11.29, 6, 0, 30, 8192, 0, '11441,11444', 'pull group 13a: the Brute 20134816 and the Mage-Lord 20134860 (10.9 yd apart); stand pull from seq 48 (dmn-r11)', 0),
('dire_maul_north', 1, 50, 'rest', 0, 349.0, 246.0, 11.4, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at stand A before pull group 13b (dmn-r11)', 0),
('dire_maul_north', 1, 51, 'move', 0, 348.0, 230.5, 11.33, 0, 0, 0, 0, 0, '', 'pull group 13b stand B: 24.0 yd from the Brute 20134836, 27.5 from the Mage-Lord 20134873; 13a dead (dmn-r11)', 0),
('dire_maul_north', 1, 52, 'pull', 0, 344.63, 205.71, 11.29, 7, 0, 30, 8192, 0, '11441,11444', 'pull group 13b: the Brute 20134836 and the Mage-Lord 20134873 (12.6 yd apart); stand pull from seq 51 (dmn-r11)', 0),
('dire_maul_north', 1, 53, 'pull', 0, 419.91, 205.62, 11.27, 9.37, 0, 0, 0, 0, '11444', 'pull group 14 (its patrol Brute died at seq 24)', 0),
('dire_maul_north', 1, 54, 'move', 0, 393.333, 196.533, 11.238, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 55, 'pull', 0, 406.28, 176.53, 2.87, 8.6, 0, 0, 0, 0, '11441,13036', 'pull group 15', 0),
('dire_maul_north', 1, 56, 'move', 0, 385.0, 168.0, 2.9, 0, 0, 0, 0, 0, '', 'pull group 16 stand: north of the pack, 23.5 yd from its Mage-Lord, 59.5 yd from pull group 17 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 57, 'pull', 0, 383.35, 138.78, -1.45, 7.28, 0, 30, 8192, 0, '11441,11444', 'pull group 16; stand pull from seq 34 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 58, 'pull', 0, 392.97, 105.68, -3.87, 5.14, 0, 0, 0, 0, '11441,13036', 'pull group 17', 0),
('dire_maul_north', 1, 59, 'pull', 0, 327.26, 130.01, -2.93, 8.18, 0, 0, 0, 0, '11441,11444', 'pull group 19', 0),
('dire_maul_north', 1, 60, 'pull', 0, 310.75, 180.33, 2.87, 11.97, 0, 0, 0, 0, '11441,13036', 'pull group 20', 0),
('dire_maul_north', 1, 61, 'pull', 0, 273.01, 195.12, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 21', 0),
('dire_maul_north', 1, 62, 'pull', 0, 280.53, 204.35, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 22', 0),
('dire_maul_north', 1, 63, 'move', 0, 282.133, 211.467, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 64, 'move', 0, 282.4, 213.333, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 65, 'move', 0, 282.667, 228.8, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 66, 'pull', 0, 281.88, 257.99, 2.94, 5, 0, 0, 0, 0, '11441', 'pull group 23', 0),
('dire_maul_north', 1, 67, 'pull', 0, 298.7, 273.23, 2.87, 11.27, 0, 0, 0, 0, '11441,13036', 'pull group 24', 0),
('dire_maul_north', 1, 68, 'pull', 0, 288.66, 317.85, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 25', 0),
('dire_maul_north', 1, 69, 'pull', 0, 279.31, 325.27, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 26', 0),
('dire_maul_north', 1, 70, 'pull', 0, 326.77, 355.72, 2.87, 7.57, 0, 0, 0, 0, '11441,13036', 'pull group 27', 0),
('dire_maul_north', 1, 71, 'boss', 14321, 384.67, 341.272, 2.864, 0, 0, 0, 0, 0, '', 'boss', 0),
('dire_maul_north', 3, 0, 'move', 0, 514.67, 585.33, -9.5, 0, 0, 0, 0, 0, '', 'to: the ramp up from the lower hall, 26.4 yd below the Reaver 20302368 and 35.5 from the Warlock 20134908; was their spawn 548.933 575.927 (dmn-r11)', 0),
('dire_maul_north', 3, 1, 'rest', 0, 514.67, 585.33, -9.5, 0, 0, 0, 1048576, 0, '', 'rest to the full lines on the ramp before pull group 0; its fight point (dmn-r11)', 0),
('dire_maul_north', 3, 2, 'move', 0, 526.67, 585.33, -4.41, 0, 0, 0, 0, 0, '', 'ramp crest stand for pull group 0: 14.8 yd from the Reaver 20302368, 24.2 from the Warlock 20134908, in sight of both (dmn-r11)', 0),
('dire_maul_north', 3, 3, 'pull', 0, 544.78, 578.2, -4.71, 5.73, 0, 30, 83894272, 0, '11448,11450', 'pull group 0: the Reaver 20302368 and the Warlock 20134908 (9.5 yd apart; his Netherwalkers come with him): stand pull from the ramp crest (seq 2), fight back on the ramp (seq 1); dmn-full3-1752 walked onto his spawn and wiped (dmn-r11)', 0),
('dire_maul_north', 3, 4, 'pull', 0, 581.5, 596.28, -4.67, 5.0, 0, 0, 0, 0, '11448', 'pull group 1', 0),
('dire_maul_north', 3, 5, 'pull', 0, 593.01, 596.73, -4.67, 5.0, 0, 0, 0, 0, '11448', 'pull group 2', 0),
('dire_maul_north', 3, 6, 'pull', 0, 592.99, 565.4, -4.76, 5.0, 0, 0, 0, 0, '11450', 'pull group 3', 0),
('dire_maul_north', 3, 7, 'pull', 0, 580.36, 565.47, -4.67, 5.0, 0, 0, 0, 0, '11448', 'pull group 4', 0),
('dire_maul_north', 3, 8, 'move', 0, 581.333, 560.533, -2.629, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 3, 9, 'move', 0, 581.333, 541.333, 8.571, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 3, 10, 'move', 0, 576.0, 541.067, 11.238, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 3, 11, 'move', 0, 541.067, 540.8, 29.638, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 3, 12, 'move', 0, 540.533, 541.333, 29.638, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 3, 13, 'pull', 0, 520.66, 558.96, 27.96, 5.18, 0, 0, 0, 0, '11448,11450', 'pull group 5', 0),
('dire_maul_north', 3, 14, 'rest', 0, 540.533, 541.333, 29.638, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before pull groups 6+7 (three elites), on the seq 10 walk point, 46.2 yd from the nearest living unit (dmn-r11b-0323: pulled 18 s after group 5 at 65 %)', 0),
('dire_maul_north', 3, 15, 'move', 0, 512.0, 559.0, 28.0, 0, 0, 0, 0, 0, '', 'pull stand for groups 6+7: 25.2/28.8 yd from the Reavers 20302374/20302373, 35.6 yd from the Warlock 20134902, 38.0 yd from group 8 (dmn-r10a-1817)', 0),
('dire_maul_north', 3, 16, 'pull', 0, 485.35, 559.46, 27.91, 11.5, 0, 30, 8192, 0, '11450,11448', 'pull groups 6+7 (two Reavers and the Warlock 10.4 yd off them: one fight); stand pull from seq 13 (dmn-r10a-1817)', 0),
('dire_maul_north', 3, 17, 'pull', 0, 491.5, 524.79, 27.92, 7.4, 0, 0, 0, 0, '11450', 'pull group 8', 0),
('dire_maul_north', 3, 18, 'move', 0, 495.467, 487.2, 30.438, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 3, 19, 'move', 0, 500.0, 485.867, 29.638, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 3, 20, 'rest', 0, 500.0, 485.867, 29.638, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before pull group 9 (three elites), on the seq 17 walk point, 59.9 yd from the nearest living unit (dmn-r11b-0323)', 0),
('dire_maul_north', 3, 21, 'move', 0, 537.61, 483.58, 29.73, 0, 0, 0, 0, 0, '', 'pull group 9 stand B: 23.6 / 26.0 / 30.9 yd to the Reaver 20302376, the Reaver 20302375 and the Warlock 20134900 (the Warlock inside the mage''s Polymorph)', 0),
('dire_maul_north', 3, 22, 'pull', 0, 563.23, 480.03, 29.49, 10.21, 0, 30, 8192, 0, '11448,11450', 'pull group 9: one creature formation (the Reaver 20302376 leads the Warlock 20134900 and the Reaver 20302375, groupAI 3: one pulled brings all three); stand pull from seq 19, after the seq 18 full rest (dmn-krom1-2249 step 175)', 0),
('dire_maul_north', 3, 23, 'rest', 0, 537.61, 483.58, 29.73, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before Captain Kromcrush (he calls two elite Reavers below 50 %), on the seq 19 stand B, 90.0 yd from him (dmn-krom2-0147 step 176)', 0),
('dire_maul_north', 3, 24, 'boss', 14325, 627.59, 481.721, 29.463, 0, 0, 0, 0, 0, '', 'boss', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 6, 0, 11441, 439.642, 134.562, -2.499, 'pack', ''),
('dire_maul_north', 1, 6, 1, 11441, 450.071, 134.044, -2.499, 'pack', ''),
('dire_maul_north', 1, 9, 0, 11441, 480.492, 171.572, 2.936, 'pack', ''),
('dire_maul_north', 1, 9, 1, 11444, 487.189, 179.82, 2.936, 'pack', ''),
('dire_maul_north', 1, 10, 0, 11441, 484.79, 192.536, 2.936, 'pack', ''),
('dire_maul_north', 1, 10, 1, 11444, 471.769, 192.862, 2.936, 'pack', ''),
('dire_maul_north', 1, 11, 0, 13160, 485.599, 275.737, 2.839, 'pack', ''),
('dire_maul_north', 1, 11, 1, 13160, 486.204, 269.364, 2.814, 'pack', ''),
('dire_maul_north', 1, 11, 2, 13160, 480.313, 257.982, 2.843, 'pack', ''),
('dire_maul_north', 1, 11, 3, 13160, 463.716, 260.146, 8.353, 'pack', ''),
('dire_maul_north', 1, 11, 4, 13160, 475.067, 258.72, 3.537, 'pack', ''),
('dire_maul_north', 1, 11, 5, 13160, 473.633, 251.753, 4.145, 'pack', ''),
('dire_maul_north', 1, 11, 6, 13160, 479.696, 272.772, 2.852, 'pack', ''),
('dire_maul_north', 1, 11, 7, 13160, 464.498, 251.446, 8.021, 'pack', ''),
('dire_maul_north', 1, 11, 8, 13160, 480.737, 264.839, 2.841, 'pack', ''),
('dire_maul_north', 1, 11, 9, 13160, 471.776, 260.137, 4.933, 'pack', ''),
('dire_maul_north', 1, 12, 0, 13160, 479.663, 296.958, 2.852, 'pack', ''),
('dire_maul_north', 1, 12, 1, 13160, 480.677, 289.149, 2.853, 'pack', ''),
('dire_maul_north', 1, 12, 2, 13160, 470.593, 313.942, 2.852, 'pack', ''),
('dire_maul_north', 1, 12, 3, 13160, 485.106, 302.305, 2.852, 'pack', ''),
('dire_maul_north', 1, 12, 4, 13160, 474.064, 294.545, 2.852, 'pack', ''),
('dire_maul_north', 1, 12, 5, 13160, 470.854, 299.795, 2.852, 'pack', ''),
('dire_maul_north', 1, 12, 6, 13160, 474.721, 286.022, 2.852, 'pack', ''),
('dire_maul_north', 1, 12, 7, 13160, 485.117, 309.853, 2.852, 'pack', ''),
('dire_maul_north', 1, 12, 8, 13160, 478.614, 315.016, 2.852, 'pack', ''),
('dire_maul_north', 1, 12, 9, 13160, 469.359, 291.64, 2.852, 'pack', ''),
('dire_maul_north', 1, 13, 0, 13036, 479.575, 340.598, 2.852, 'pack', ''),
('dire_maul_north', 1, 13, 1, 13036, 475.894, 342.681, 2.852, 'pack', ''),
('dire_maul_north', 1, 15, 0, 14321, 385.594, 316.105, 11.221, 'pack', ''),
('dire_maul_north', 1, 16, 0, 11441, 445.038, 350.688, 2.936, 'pack', ''),
('dire_maul_north', 1, 16, 1, 13036, 438.79, 359.04, 3.86, 'pack', ''),
('dire_maul_north', 1, 16, 2, 13036, 450.12, 359.17, 3.86, 'pack', ''),
('dire_maul_north', 1, 16, 3, 13036, 444.55, 344.04, 2.85, 'pack', ''),
('dire_maul_north', 1, 17, 0, 11441, 402.45, 333.237, 2.931, 'pack', ''),
('dire_maul_north', 1, 17, 1, 13036, 406.439, 338.762, 2.852, 'pack', ''),
('dire_maul_north', 1, 17, 2, 13036, 406.226, 329.314, 2.85, 'pack', ''),
('dire_maul_north', 1, 17, 3, 13036, 408.598, 334.396, 2.85, 'pack', ''),
('dire_maul_north', 1, 19, 0, 11444, 386.408, 340.569, 2.865, 'pack', ''),
('dire_maul_north', 1, 24, 0, 11441, 350.716, 306.468, 11.207, 'pack', ''),
('dire_maul_north', 1, 27, 0, 11441, 436.962, 297.392, 11.203, 'pack', ''),
('dire_maul_north', 1, 31, 0, 11441, 332.414, 296.704, 11.204, 'pack', ''),
('dire_maul_north', 1, 35, 0, 11441, 420.708, 212.934, 11.215, 'pack', ''),
('dire_maul_north', 1, 35, 1, 11444, 413.308, 200.467, 11.298, 'pack', ''),
('dire_maul_north', 1, 35, 2, 11444, 425.703, 203.455, 11.29, 'pack', ''),
('dire_maul_north', 1, 40, 0, 11441, 445.91, 312.81, 11.2, 'pack', ''),
('dire_maul_north', 1, 40, 1, 13036, 449.235, 303.397, 11.203, 'pack', ''),
('dire_maul_north', 1, 40, 2, 13036, 444.306, 309.411, 11.203, 'pack', ''),
('dire_maul_north', 1, 40, 3, 13036, 442.473, 301.87, 11.203, 'pack', ''),
('dire_maul_north', 1, 40, 4, 13036, 442.294, 294.801, 11.203, 'pack', ''),
('dire_maul_north', 1, 40, 5, 13036, 435.138, 301.784, 11.203, 'pack', ''),
('dire_maul_north', 1, 43, 0, 11441, 412.003, 245.51, 11.207, 'pack', ''),
('dire_maul_north', 1, 43, 1, 11441, 412.003, 245.51, 11.207, 'patrol', ''),
('dire_maul_north', 1, 45, 0, 11441, 357.218, 267.025, 11.205, 'pack', ''),
('dire_maul_north', 1, 45, 1, 11441, 357.218, 267.025, 11.205, 'patrol', ''),
('dire_maul_north', 1, 46, 0, 11444, 324.012, 296.401, 11.29, 'pack', ''),
('dire_maul_north', 1, 46, 1, 11444, 325.699, 305.354, 11.286, 'pack', ''),
('dire_maul_north', 1, 49, 0, 11441, 352.292, 219.206, 11.287, 'pack', ''),
('dire_maul_north', 1, 49, 1, 11444, 341.384, 219.696, 11.287, 'pack', ''),
('dire_maul_north', 1, 52, 0, 11441, 338.808, 208.337, 11.287, 'pack', ''),
('dire_maul_north', 1, 52, 1, 11444, 350.451, 203.075, 11.293, 'pack', ''),
('dire_maul_north', 1, 53, 0, 11444, 413.308, 200.467, 11.298, 'pack', ''),
('dire_maul_north', 1, 53, 1, 11444, 425.703, 203.455, 11.29, 'pack', ''),
('dire_maul_north', 1, 55, 0, 11441, 404.442, 180.283, 2.935, 'pack', ''),
('dire_maul_north', 1, 55, 1, 13036, 410.639, 177.99, 2.853, 'pack', ''),
('dire_maul_north', 1, 55, 2, 13036, 402.419, 174.723, 2.853, 'pack', ''),
('dire_maul_north', 1, 55, 3, 13036, 407.62, 173.121, 2.853, 'pack', ''),
('dire_maul_north', 1, 57, 0, 11441, 387.546, 135.562, -2.5, 'pack', ''),
('dire_maul_north', 1, 57, 1, 11441, 378.439, 136.133, -2.501, 'pack', ''),
('dire_maul_north', 1, 57, 2, 11444, 384.076, 144.653, 0.655, 'pack', ''),
('dire_maul_north', 1, 58, 0, 11441, 391.712, 102.586, -3.804, 'pack', ''),
('dire_maul_north', 1, 58, 1, 13036, 395.594, 103.891, -3.887, 'pack', ''),
('dire_maul_north', 1, 58, 2, 13036, 393.876, 107.094, -3.887, 'pack', ''),
('dire_maul_north', 1, 58, 3, 13036, 390.69, 109.13, -3.887, 'pack', ''),
('dire_maul_north', 1, 59, 0, 11441, 321.913, 132.877, -2.499, 'pack', ''),
('dire_maul_north', 1, 59, 1, 11441, 325.94, 124.511, -3.804, 'pack', ''),
('dire_maul_north', 1, 59, 2, 11444, 333.932, 132.645, -2.5, 'pack', ''),
('dire_maul_north', 1, 60, 0, 11441, 312.086, 182.917, 2.936, 'pack', ''),
('dire_maul_north', 1, 60, 1, 13036, 303.33, 183.25, 2.85, 'pack', ''),
('dire_maul_north', 1, 60, 2, 13036, 308.98, 175.87, 2.85, 'pack', ''),
('dire_maul_north', 1, 60, 3, 13036, 318.6, 179.27, 2.85, 'pack', ''),
('dire_maul_north', 1, 61, 0, 11444, 273.006, 195.121, 2.936, 'pack', ''),
('dire_maul_north', 1, 62, 0, 11444, 280.528, 204.355, 2.936, 'pack', ''),
('dire_maul_north', 1, 66, 0, 11441, 281.884, 257.988, 2.936, 'pack', ''),
('dire_maul_north', 1, 67, 0, 11441, 292.932, 264.732, 2.95, 'pack', ''),
('dire_maul_north', 1, 67, 1, 13036, 299.912, 276.547, 2.849, 'pack', ''),
('dire_maul_north', 1, 67, 2, 13036, 298.215, 272.371, 2.848, 'pack', ''),
('dire_maul_north', 1, 67, 3, 13036, 303.761, 279.273, 2.851, 'pack', ''),
('dire_maul_north', 1, 68, 0, 11444, 288.657, 317.849, 2.936, 'pack', ''),
('dire_maul_north', 1, 69, 0, 11444, 279.307, 325.271, 2.936, 'pack', ''),
('dire_maul_north', 1, 70, 0, 11441, 326.912, 360.968, 2.936, 'pack', ''),
('dire_maul_north', 1, 70, 1, 13036, 325.609, 351.804, 2.853, 'pack', ''),
('dire_maul_north', 1, 70, 2, 13036, 333.273, 354.774, 2.852, 'pack', ''),
('dire_maul_north', 1, 70, 3, 13036, 321.282, 355.346, 2.852, 'pack', ''),
('dire_maul_north', 3, 3, 0, 11448, 548.933, 575.927, -4.671, 'pack', ''),
('dire_maul_north', 3, 3, 1, 11450, 540.626, 580.467, -4.755, 'pack', ''),
('dire_maul_north', 3, 4, 0, 11448, 581.503, 596.278, -4.671, 'pack', ''),
('dire_maul_north', 3, 5, 0, 11448, 593.01, 596.731, -4.671, 'pack', ''),
('dire_maul_north', 3, 6, 0, 11450, 593.228, 565.12, -4.671, 'pack', ''),
('dire_maul_north', 3, 7, 0, 11448, 580.365, 565.465, -4.671, 'pack', ''),
('dire_maul_north', 3, 13, 0, 11448, 518.04, 562.212, 27.999, 'pack', ''),
('dire_maul_north', 3, 13, 1, 11450, 522.958, 554.504, 28.001, 'pack', ''),
('dire_maul_north', 3, 16, 0, 11450, 483.424, 555.2, 27.912, 'pack', ''),
('dire_maul_north', 3, 16, 1, 11450, 487.285, 563.714, 27.912, 'pack', ''),
('dire_maul_north', 3, 16, 2, 11448, 476.998, 565.548, 27.998, 'pack', ''),
('dire_maul_north', 3, 17, 0, 11450, 497.733, 523.807, 27.998, 'pack', ''),
('dire_maul_north', 3, 17, 1, 11450, 484.101, 523.808, 27.998, 'pack', ''),
('dire_maul_north', 3, 22, 0, 11448, 568.204, 479.525, 29.547, 'pack', ''),
('dire_maul_north', 3, 22, 1, 11450, 563.17, 488.312, 29.463, 'pack', ''),
('dire_maul_north', 3, 22, 2, 11450, 558.31, 472.244, 29.464, 'pack', ''),
('dire_maul_north', 3, 24, 0, 14325, 627.59, 481.721, 29.463, 'boss', '');
UPDATE `ai_dungeon_plan` SET `cc_priority` = '11450,11448,11444,11445' WHERE `plan` = 'dire_maul_north';
UPDATE `ai_dungeon_step` SET `comment` = 'pull group 9: one formation (the Reaver 20302376 leads the Warlock 20134900 and the Reaver 20302375, groupAI 3); stand pull from seq 21 after the seq 20 full rest; Reavers first in cc_priority: one Reaver sheeped (dmn-r11b2 step 182)' WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` = 22;
-- from dmn-r14b.sql
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` BETWEEN 47 AND 52;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` BETWEEN 47 AND 52;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 47, 'rest', 0, 357.22, 267.02, 11.21, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at F (the group 10 spot) before the group 13 formation; its fight point (dmn-r14b)', 0),
('dire_maul_north', 1, 48, 'move', 0, 349.0, 246.0, 11.4, 0, 0, 0, 0, 0, '', 'group 13 stand A: 27.0 yd from the Brute 20134816, 27.4 from the Mage-Lord 20134860 (dmn-r14b)', 0),
('dire_maul_north', 1, 49, 'pull', 0, 346.84, 219.45, 11.29, 6, 0, 30, 83894272, 0, '11441,11444', 'pull group 13: shoot the Brute 20134816 / Mage-Lord 20134860 from A; their creature formation (leader 20134836, groupAI 3) brings 20134836 + 20134873 too, owned by seq 52; fight back at F (seq 47) (dmn-r14b)', 0),
('dire_maul_north', 1, 50, 'rest', 0, 357.22, 267.02, 11.21, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at F after the group 13 formation (dmn-r14b)', 0),
('dire_maul_north', 1, 51, 'move', 0, 348.0, 230.5, 11.33, 0, 0, 0, 0, 0, '', 'stand B for the 13b pair: 24.0 yd from the Brute 20134836, 27.5 from the Mage-Lord 20134873; normally dead with the formation at seq 49 (dmn-r14b)', 0),
('dire_maul_north', 1, 52, 'pull', 0, 344.63, 205.71, 11.29, 7, 0, 30, 8192, 0, '11441,11444', 'group 13b pair (formation leader Brute 20134836 + Mage-Lord 20134873): owns them so step 116 never judges them; dead after seq 49 in a normal run, stand pull from seq 51 otherwise (dmn-r14b)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 49, 0, 11441, 352.292, 219.206, 11.287, 'pack', 'Brute 20134816 (formation 20134836)'),
('dire_maul_north', 1, 49, 1, 11444, 341.384, 219.696, 11.287, 'pack', 'Mage-Lord 20134860 (formation 20134836)'),
('dire_maul_north', 1, 52, 0, 11441, 338.808, 208.337, 11.287, 'pack', 'Brute 20134836 (formation leader)'),
('dire_maul_north', 1, 52, 1, 11444, 350.451, 203.075, 11.293, 'pack', 'Mage-Lord 20134873 (formation 20134836)');
-- from dmn-r15.sql
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` BETWEEN 8 AND 10;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` BETWEEN 8 AND 10;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 2, 8, 'move', 0, 453.5, 540.2, -22.1, 0, 0, 0, 0, 0, '', 'stand S for the Carrion Swarmers (pull group 3): 27.7 yd from 20300713, 29.8 from 20300710, 31.1 from 20300716; healer in reach of the fight (dmn-r15)', 0),
('dire_maul_north', 2, 9, 'pull', 0, 491.95, 543.17, -25.39, 19.1, 0, 30, 8192, 0, '13160', 'pull group 3, the ten Carrion Swarmers: stand pull from seq 8 (dmn-s88: the plain pull walked the tank 43 yd off the party into the pack, dead in 14 s, healer out of reach) (dmn-r15)', 0),
('dire_maul_north', 2, 10, 'move', 0, 545.0, 560.0, -25.3, 0, 0, 0, 0, 0, '', 'pull group 4 approach (old seq 9; the duplicate move on this point, Guard Slip''kik left alone, dropped) (dmn-r15)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 2, 9, 0, 13160, 500.092, 557.059, -25.401, 'pack', ''),
('dire_maul_north', 2, 9, 1, 13160, 498.941, 543.077, -25.383, 'pack', ''),
('dire_maul_north', 2, 9, 2, 13160, 497.374, 533.127, -25.386, 'pack', ''),
('dire_maul_north', 2, 9, 3, 13160, 481.627, 550.035, -25.373, 'pack', ''),
('dire_maul_north', 2, 9, 4, 13160, 491.605, 539.560, -25.378, 'pack', ''),
('dire_maul_north', 2, 9, 5, 13160, 488.495, 558.749, -25.407, 'pack', ''),
('dire_maul_north', 2, 9, 6, 13160, 480.656, 535.880, -25.376, 'pack', ''),
('dire_maul_north', 2, 9, 7, 13160, 490.175, 530.082, -25.400, 'pack', ''),
('dire_maul_north', 2, 9, 8, 13160, 506.010, 539.586, -25.387, 'pack', ''),
('dire_maul_north', 2, 9, 9, 13160, 484.566, 544.573, -25.374, 'pack', '');
-- from dmn-r16.sql
UPDATE `ai_dungeon_step` SET `x` = 393.333, `y` = 320.0, `z` = 9.905,
  `comment` = 'ramp stand T for the east edge Brute 20201617 (the stand of seq 30/34): 21.8 / 23.1 / 23.7 yd from the 20134821 / 20201617 / 20201615 lanes; R (17.3-19.2 yd, ledge level) drew arrival fights from up to three lanes (dmn-r16)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 26 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `comment` = 'the east edge Brute 20201617 (lane 802016170) alone: stand pull from seq 26 (T), fight back at S2b (seq 25); its west twin 20201615 has its own row (seq 31) (dmn-r16: stand R -> T)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 27 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = 427.0, `y` = 284.0, `z` = 11.03,
  `comment` = 'ring stand Q for the ring Brute 20201621: 22.1 yd from its ring, its north-east arc in shot, 73+ yd from the group 13 formation (dmn-r16)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 42 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `param` = 30, `flags` = 16785408,
  `comment` = 'pull group 9, the ring Brute 20201621: stand pull from seq 42 (Q), no walk; a plain pull walked the tank onto the ring 20-26 yd from the group 13 formation (dmn-r15c, 3 wipes) (dmn-r16)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 43 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = 427.0, `y` = 284.0, `z` = 11.03,
  `comment` = 'ring stand Q for the ring Brute 20201619: 21.9 yd from its ring, its north-east arc in shot (dmn-r16)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 44 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `param` = 30, `flags` = 16785408,
  `comment` = 'pull group 10, the ring Brute 20201619: stand pull from seq 44 (Q), no walk; same ring and same group 13 risk as seq 43 (dmn-r16)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 45 AND `kind` = 'pull';
-- from dmn-r17.sql
UPDATE `ai_dungeon_step` SET `flags` = 620765184,
  `comment` = 'Brute 20134821 + Mage-Lords 20134841/42: body pull from T (seq 34), party at S2b (seq 33) first, tank alone to the lip and back (dmn-r17)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 35 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `param` = 22, `flags` = 151003136,
  `comment` = 'ring Brute 20201621: stand pull from Q (seq 42), no walk; lead and way clearance 22 yd (Q 22 yd from the ring) (dmn-r17)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 43 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `param` = 22, `flags` = 151003136,
  `comment` = 'ring Brute 20201619: stand pull from Q (seq 44), no walk; lead and way clearance 22 yd (Q 22 yd from the ring) (dmn-r17)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 45 AND `kind` = 'pull';
-- from dmn-r18-varb-1218.sql
UPDATE `ai_dungeon_step` SET `param` = 22, `flags` = 754982912,
  `comment` = 'west edge Brute 20201615: body pull from T (seq 30), party at S2b (seq 29) first; way clearance 22 yd (dmn-r18b)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 31 AND `kind` = 'pull';
-- from dmn-r18-step91-1218.sql
UPDATE `ai_dungeon_step` SET `param` = 22, `flags` = 218112000,
  `comment` = 'ledge-edge Brute 20134835: stand pull from seq 23, fight back at seq 22, clear 22 yd (dmn-91-fix-1218)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 24 AND `kind` = 'pull' AND `flags` = 16785408;
-- from dmn-r18-step102-1218.sql
UPDATE `ai_dungeon_step` SET `radius` = 3.0,
  `comment` = 'pull group 14: the Mage-Lords 20134841/42 die with the step-102 formation; radius 3 so 102 body row owns them (dmn-r18-step102)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 53 AND `kind` = 'pull';
-- from dmn-r19-varb-1218.sql
UPDATE `ai_dungeon_step` SET `x` = 393.067, `y` = 336.0, `z` = 2.971,
  `comment` = 'rest at ramp foot A before the Brute 20134821 formation; fight point of seq 35: 37.8 yd from its lane, 51.6 yd from the ring (dmn-r19)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 33 AND `kind` = 'rest';
UPDATE `ai_dungeon_step` SET `param` = 22, `flags` = 754982912
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 35 AND `kind` = 'pull';
-- from dmn-r20-vara-1218.sql
UPDATE `ai_dungeon_step` SET `flags` = 134225920,
  `comment` = 'pull group 10, ring Brute 20201619: stand pull from seq 44 (Q), walk allowed so a kill out of sight ends the row (dmn-r20a)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 45 AND `kind` = 'pull';
-- from dmn-r21-vara-1218.sql
UPDATE `ai_dungeon_step` SET `param` = 30, `flags` = 8192,
  `comment` = 'pull group 1 (Brute 20134819 + Mage-Lord 20134862): stand pull from seq 8, fight 38+ yd from group 2 (dmn-r21a)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 9 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `param` = 10,
  `comment` = 'west edge Brute 20201615: body pull from T (seq 30), party at S2b (seq 29) first; way clearance 10 yd, ring laps 11.8+ (dmn-r21)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 31 AND `kind` = 'pull';
-- from dmn-r22-1218.sql
DELETE FROM `ai_boss_tactic` WHERE `map` = 429 AND `boss_entry` = 11448 AND `kind` = 'kill_first';
INSERT INTO `ai_boss_tactic` (`map`, `boss_entry`, `kind`, `target_entry`, `spell_id`, `priority`, `param`, `comment`) VALUES
(429, 11448, 'kill_first', 11448, 0, 1, 0, 'Gordok Warlock 11448: engaged Warlock first; it casts from range on the healer (dmn-r22)');
-- from dmn-full3-b-1218-1842-fix2.sql
UPDATE `ai_dungeon_step` SET `param` = 10, `flags` = 754982912,
  `comment` = 'east edge Brute 20201617: body pull from T (seq 26), party at S2b (seq 25) first; way clearance 10 yd, as seq 31 (dmn-full3 fix2)'
  WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 27 AND `kind` = 'pull';
COMMIT;
