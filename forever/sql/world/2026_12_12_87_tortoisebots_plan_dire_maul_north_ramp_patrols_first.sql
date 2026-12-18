-- dire_maul_north: map 429, 5 legs, 181 steps, 73 pull groups, 235 unit rows
--
-- The live runs dmn-r10a-1817 and dmn-r11a-0324 (level 58) both died at global step 88 (leg 1 seq 21), the walk 393.6 315.467 ->
-- 420.0 322.0 to group 8's ledge stand, before any stand pull was sent. The north ramp is on two patrol lanes and beside four more:
-- Guard Fengus 14321 (lane 800843790) walks the ramp and the whole north corridor, the Mage-Lord 11444 (spawn 20201698, lane
-- 802016980) comes down the ramp 6.5 yd from the walk and its only unit row was a patrol row of pull group 5, which never holds a
-- row, so nothing pulled it; four ledge-edge Brutes (spawns 20134835, 20134821, 20201615, 20201617) run the ledge's north edge
-- 10.7-19.2 yd from the ramp top, inside every ledge point.
--
-- The fix: three stands and six stand pulls before the walk to group 8's stand - S1 414.0 336.5 2.97 on the lower corridor first for
-- Guard Fengus and then for the Mage-Lord, the ramp points S2a 393.25 330.0 5.57 and S2b 393.3 324.0 8.17 for the four Brutes, each
-- pulled from its stand with the no-walk flag, so an unshot patroller pauses the run naming itself instead of a plain pull from the
-- stand across the ledge.
--   | seq | kind | x y z | flags | units | was |
--   | 16 | move | 414.0 336.5 2.97 | 0 | | new |
--   | 17 | pull | 414.038 340.912 2.852 | 16785408 | 14321 | new |
--   | 19 | pull | 386.508 335.908 4.06 | 16785408 | 11444 | new |
--   | 21-22 | move | 393.6 336.533 2.971 / 393.067 336.0 2.971 | 0 | | the old seq 17-18 |
--   | 23 | move | 393.25 330.0 5.57 | 0 | | new |
--   | 24 | pull | 390.459 305.043 11.212 | 16785408 | 11441 (20134835) | the old seq 22 |
--   | 26 | pull | 393.205 298.152 11.209 | 16785408 | 11441 (20134821) | the old seq 24 |
--   | 28, 30 | pull | 393.103 296.272 11.203 / 393.602 296.909 11.203 | 16785408 | 11441 (20201615, 20201617) | new |
--   | 34-35 | move, pull | 420.0 322.0 15.238, group 8 | 8192 | the group 8 pack | the old seq 25-26 |
--   | 36-61 | | the old seq 27-52 | | | |
--
-- Nine steps added (leg 1 is 62 rows); the old seq 16 (400.0 336.267) and 21-24 rows are dropped and every later row keeps its
-- values. Idempotent: leg 1 unit rows from seq 13 and step rows from seq 16 are deleted and inserted again in one transaction; never
-- edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` >= 13;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` >= 16;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 16, 'move', 0, 414.0, 336.5, 2.97, 0, 0, 0, 0, 0, '', 'stand for Guard Fengus and the ramp Mage-Lord: 27.5 yd from the Mage-Lord lane 802016980 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 17, 'pull', 0, 414.038, 340.912, 2.852, 5, 0, 30, 16785408, 0, '14321', 'Guard Fengus first: his lane 800843790 runs over the ramp and this corridor; stand pull from seq 16, waits for his lap (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 18, 'move', 0, 414.0, 336.5, 2.97, 0, 0, 0, 0, 0, '', 'stand for the ramp Mage-Lord 20201698', 0),
('dire_maul_north', 1, 19, 'pull', 0, 386.508, 335.908, 4.06, 5, 0, 30, 16785408, 0, '11444', 'the ramp Mage-Lord 20201698 (lane 802016980, 6.5 yd from the ramp walk; its group-5 patrol row never held): stand pull from seq 18 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 20, 'rest', 0, 414.0, 336.5, 2.97, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before the ramp Brutes', 0),
('dire_maul_north', 1, 21, 'move', 0, 393.6, 336.533, 2.971, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 22, 'move', 0, 393.067, 336.0, 2.971, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 23, 'move', 0, 393.25, 330.0, 5.57, 0, 0, 0, 0, 0, '', 'ramp stand for the Brute 20134835: 25.1 yd from its lane 801348350, 32+ yd from the other edge lanes', 0),
('dire_maul_north', 1, 24, 'pull', 0, 390.459, 305.043, 11.212, 5, 0, 30, 16785408, 0, '11441', 'ledge-edge Brute 20134835 (lane 801348350, 10.7 yd from the ramp top); stand pull from seq 23 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 25, 'move', 0, 393.3, 324.0, 8.17, 0, 0, 0, 0, 0, '', 'ramp stand for the three other ledge-edge Brutes: 25.8/27.7/27.1 yd from lanes 801348210/802016150/802016170', 0),
('dire_maul_north', 1, 26, 'pull', 0, 393.205, 298.152, 11.209, 5, 0, 30, 16785408, 0, '11441', 'ledge-edge Brute 20134821 (lane 801348210, 17.3 yd from the ramp top); stand pull from seq 25 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 27, 'move', 0, 393.3, 324.0, 8.17, 0, 0, 0, 0, 0, '', 'ramp stand for the Brute 20201615', 0),
('dire_maul_north', 1, 28, 'pull', 0, 393.103, 296.272, 11.203, 5, 0, 30, 16785408, 0, '11441', 'ledge-edge Brute 20201615 (lane 802016150, 19.2 yd from the ramp top; was in group 12); stand pull from seq 27 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 29, 'move', 0, 393.3, 324.0, 8.17, 0, 0, 0, 0, 0, '', 'ramp stand for the Brute 20201617', 0),
('dire_maul_north', 1, 30, 'pull', 0, 393.602, 296.909, 11.203, 5, 0, 30, 16785408, 0, '11441', 'ledge-edge Brute 20201617 (lane 802016170, 18.6 yd from the ramp top; group 8''s patrol), shot on the north edge 29+ yd from its pack; stand pull from seq 29 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 31, 'rest', 0, 393.3, 324.0, 8.17, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before group 8 (four ledge-edge Brutes dead)', 0),
('dire_maul_north', 1, 32, 'move', 0, 393.333, 320.0, 9.905, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 33, 'move', 0, 393.6, 315.467, 11.238, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 34, 'move', 0, 420.0, 322.0, 15.238, 0, 0, 0, 0, 0, '', 'pull group 8 stand: 25.2 yd from its pack, every courtyard lane dead (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 35, 'pull', 0, 442.33, 303.07, 11.2, 16.38, 0, 30, 8192, 0, '11441,13036', 'pull group 8; stand pull from seq 34 (all four ledge-edge Brutes dead)', 0),
('dire_maul_north', 1, 36, 'move', 0, 423.467, 280.533, 11.238, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 37, 'move', 0, 422.133, 277.333, 13.105, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 38, 'pull', 0, 412.0, 245.51, 11.21, 6.0, 0, 0, 0, 0, '11441', 'pull group 9', 0),
('dire_maul_north', 1, 39, 'move', 0, 384.0, 256.0, 11.505, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 40, 'pull', 0, 357.22, 267.02, 11.2, 6.0, 0, 0, 0, 0, '11441', 'pull group 10', 0),
('dire_maul_north', 1, 41, 'pull', 0, 327.38, 299.49, 11.26, 12.1, 0, 0, 0, 0, '11444,11441', 'pull group 12', 0),
('dire_maul_north', 1, 42, 'pull', 0, 345.73, 212.58, 11.29, 11.61, 0, 0, 0, 0, '11441,11444', 'pull group 13', 0),
('dire_maul_north', 1, 43, 'pull', 0, 419.91, 205.62, 11.27, 9.37, 0, 0, 0, 0, '11444', 'pull group 14 (its patrol Brute died at seq 24)', 0),
('dire_maul_north', 1, 44, 'move', 0, 393.333, 196.533, 11.238, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 45, 'pull', 0, 406.28, 176.53, 2.87, 8.6, 0, 0, 0, 0, '11441,13036', 'pull group 15', 0),
('dire_maul_north', 1, 46, 'move', 0, 385, 168, 2.9, 0, 0, 0, 0, 0, '', 'pull group 16 stand: north of the pack, 23.5 yd from its Mage-Lord, 59.5 yd from pull group 17 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 47, 'pull', 0, 383.35, 138.78, -1.45, 7.28, 0, 30, 8192, 0, '11441,11444', 'pull group 16; stand pull from seq 34 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 48, 'pull', 0, 392.97, 105.68, -3.87, 5.14, 0, 0, 0, 0, '11441,13036', 'pull group 17', 0),
('dire_maul_north', 1, 49, 'pull', 0, 327.26, 130.01, -2.93, 8.18, 0, 0, 0, 0, '11441,11444', 'pull group 19', 0),
('dire_maul_north', 1, 50, 'pull', 0, 310.75, 180.33, 2.87, 11.97, 0, 0, 0, 0, '11441,13036', 'pull group 20', 0),
('dire_maul_north', 1, 51, 'pull', 0, 273.01, 195.12, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 21', 0),
('dire_maul_north', 1, 52, 'pull', 0, 280.53, 204.35, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 22', 0),
('dire_maul_north', 1, 53, 'move', 0, 282.133, 211.467, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 54, 'move', 0, 282.4, 213.333, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 55, 'move', 0, 282.667, 228.8, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 56, 'pull', 0, 281.88, 257.99, 2.94, 5, 0, 0, 0, 0, '11441', 'pull group 23', 0),
('dire_maul_north', 1, 57, 'pull', 0, 298.7, 273.23, 2.87, 11.27, 0, 0, 0, 0, '11441,13036', 'pull group 24', 0),
('dire_maul_north', 1, 58, 'pull', 0, 288.66, 317.85, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 25', 0),
('dire_maul_north', 1, 59, 'pull', 0, 279.31, 325.27, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 26', 0),
('dire_maul_north', 1, 60, 'pull', 0, 326.77, 355.72, 2.87, 7.57, 0, 0, 0, 0, '11441,13036', 'pull group 27', 0),
('dire_maul_north', 1, 61, 'boss', 14321, 384.67, 341.272, 2.864, 0, 0, 0, 0, 0, '', 'boss', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 13, 0, '13036', 479.575, 340.598, 2.852, 'pack', ''),
('dire_maul_north', 1, 13, 1, '13036', 475.894, 342.681, 2.852, 'pack', ''),
('dire_maul_north', 1, 14, 0, 11441, 445.038, 350.688, 2.936, 'pack', ''),
('dire_maul_north', 1, 14, 1, 13036, 438.79, 359.04, 3.86, 'pack', ''),
('dire_maul_north', 1, 14, 2, 13036, 450.12, 359.17, 3.86, 'pack', ''),
('dire_maul_north', 1, 14, 3, 13036, 444.55, 344.04, 2.85, 'pack', ''),
('dire_maul_north', 1, 15, 0, 11441, 402.45, 333.237, 2.931, 'pack', ''),
('dire_maul_north', 1, 15, 1, 13036, 406.439, 338.762, 2.852, 'pack', ''),
('dire_maul_north', 1, 15, 2, 13036, 406.226, 329.314, 2.85, 'pack', ''),
('dire_maul_north', 1, 15, 3, 13036, 408.598, 334.396, 2.85, 'pack', ''),
('dire_maul_north', 1, 17, 0, '14321', 385.594, 316.105, 11.221, 'pack', ''),
('dire_maul_north', 1, 19, 0, '11444', 386.408, 340.569, 2.865, 'pack', ''),
('dire_maul_north', 1, 24, 0, '11441', 350.716, 306.468, 11.207, 'pack', ''),
('dire_maul_north', 1, 26, 0, '11441', 420.708, 212.934, 11.215, 'pack', ''),
('dire_maul_north', 1, 28, 0, '11441', 332.414, 296.704, 11.204, 'pack', ''),
('dire_maul_north', 1, 30, 0, '11441', 436.962, 297.392, 11.203, 'pack', ''),
('dire_maul_north', 1, 35, 0, 11441, 445.91, 312.81, 11.2, 'pack', ''),
('dire_maul_north', 1, 35, 1, 13036, 449.235, 303.397, 11.203, 'pack', ''),
('dire_maul_north', 1, 35, 2, 13036, 444.306, 309.411, 11.203, 'pack', ''),
('dire_maul_north', 1, 35, 3, 13036, 442.473, 301.87, 11.203, 'pack', ''),
('dire_maul_north', 1, 35, 4, 13036, 442.294, 294.801, 11.203, 'pack', ''),
('dire_maul_north', 1, 35, 5, 13036, 435.138, 301.784, 11.203, 'pack', ''),
('dire_maul_north', 1, 38, 0, 11441, 412.003, 245.51, 11.207, 'pack', ''),
('dire_maul_north', 1, 38, 1, 11441, 412.003, 245.51, 11.207, 'patrol', ''),
('dire_maul_north', 1, 40, 0, 11441, 357.218, 267.025, 11.205, 'pack', ''),
('dire_maul_north', 1, 40, 1, 11441, 357.218, 267.025, 11.205, 'patrol', ''),
('dire_maul_north', 1, 41, 0, 11444, 324.012, 296.401, 11.29, 'pack', ''),
('dire_maul_north', 1, 41, 1, 11444, 325.699, 305.354, 11.286, 'pack', ''),
('dire_maul_north', 1, 42, 0, 11441, 352.292, 219.206, 11.287, 'pack', ''),
('dire_maul_north', 1, 42, 1, 11441, 338.808, 208.337, 11.287, 'pack', ''),
('dire_maul_north', 1, 42, 2, 11444, 341.384, 219.696, 11.287, 'pack', ''),
('dire_maul_north', 1, 42, 3, 11444, 350.451, 203.075, 11.293, 'pack', ''),
('dire_maul_north', 1, 43, 0, 11444, 413.308, 200.467, 11.298, 'pack', ''),
('dire_maul_north', 1, 43, 1, 11444, 425.703, 203.455, 11.29, 'pack', ''),
('dire_maul_north', 1, 45, 0, 11441, 404.442, 180.283, 2.935, 'pack', ''),
('dire_maul_north', 1, 45, 1, 13036, 410.639, 177.99, 2.853, 'pack', ''),
('dire_maul_north', 1, 45, 2, 13036, 402.419, 174.723, 2.853, 'pack', ''),
('dire_maul_north', 1, 45, 3, 13036, 407.62, 173.121, 2.853, 'pack', ''),
('dire_maul_north', 1, 47, 0, 11441, 387.546, 135.562, -2.5, 'pack', ''),
('dire_maul_north', 1, 47, 1, 11441, 378.439, 136.133, -2.501, 'pack', ''),
('dire_maul_north', 1, 47, 2, 11444, 384.076, 144.653, 0.655, 'pack', ''),
('dire_maul_north', 1, 48, 0, 11441, 391.712, 102.586, -3.804, 'pack', ''),
('dire_maul_north', 1, 48, 1, 13036, 395.594, 103.891, -3.887, 'pack', ''),
('dire_maul_north', 1, 48, 2, 13036, 393.876, 107.094, -3.887, 'pack', ''),
('dire_maul_north', 1, 48, 3, 13036, 390.69, 109.13, -3.887, 'pack', ''),
('dire_maul_north', 1, 49, 0, 11441, 321.913, 132.877, -2.499, 'pack', ''),
('dire_maul_north', 1, 49, 1, 11441, 325.94, 124.511, -3.804, 'pack', ''),
('dire_maul_north', 1, 49, 2, 11444, 333.932, 132.645, -2.5, 'pack', ''),
('dire_maul_north', 1, 50, 0, 11441, 312.086, 182.917, 2.936, 'pack', ''),
('dire_maul_north', 1, 50, 1, 13036, 303.33, 183.25, 2.85, 'pack', ''),
('dire_maul_north', 1, 50, 2, 13036, 308.98, 175.87, 2.85, 'pack', ''),
('dire_maul_north', 1, 50, 3, 13036, 318.6, 179.27, 2.85, 'pack', ''),
('dire_maul_north', 1, 51, 0, 11444, 273.006, 195.121, 2.936, 'pack', ''),
('dire_maul_north', 1, 52, 0, 11444, 280.528, 204.355, 2.936, 'pack', ''),
('dire_maul_north', 1, 56, 0, 11441, 281.884, 257.988, 2.936, 'pack', ''),
('dire_maul_north', 1, 57, 0, 11441, 292.932, 264.732, 2.95, 'pack', ''),
('dire_maul_north', 1, 57, 1, 13036, 299.912, 276.547, 2.849, 'pack', ''),
('dire_maul_north', 1, 57, 2, 13036, 298.215, 272.371, 2.848, 'pack', ''),
('dire_maul_north', 1, 57, 3, 13036, 303.761, 279.273, 2.851, 'pack', ''),
('dire_maul_north', 1, 58, 0, 11444, 288.657, 317.849, 2.936, 'pack', ''),
('dire_maul_north', 1, 59, 0, 11444, 279.307, 325.271, 2.936, 'pack', ''),
('dire_maul_north', 1, 60, 0, 11441, 326.912, 360.968, 2.936, 'pack', ''),
('dire_maul_north', 1, 60, 1, 13036, 325.609, 351.804, 2.853, 'pack', ''),
('dire_maul_north', 1, 60, 2, 13036, 333.273, 354.774, 2.852, 'pack', ''),
('dire_maul_north', 1, 60, 3, 13036, 321.282, 355.346, 2.852, 'pack', '');
COMMIT;
