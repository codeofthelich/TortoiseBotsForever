-- dire_maul_north: map 429, 5 legs, 170 steps, 69 pull groups, 240 unit rows
--
-- The live run dmn-r10a-1817 (2026-12-11, level 58) stopped at step 88 (leg 1 seq 21, group 8's ledge stand 420 322 15.238):
-- the party was attacked on arrival, before any stand-pull order, by the courtyard lane Brutes 20134835 (lane 801348350, 20.1
-- yd flat from the stand) and 20134821 (lane 801348210, 23.9 yd) and a Mastiff; three died and the run paused. Steps 150-156
-- (leg 3 seq 12-18, Captain Kromcrush's floor, the first time a run reached it) cost 18 deaths, all to Gordok Reaver 11450:
-- groups 6's two Reavers were a plain walk-in pull with group 7's Warlock 20134902 standing 10.4 yd off them (three elites in
-- one fight, wipe), and group 9 was a plain pull too.
--
-- The fix: the two lane Brutes die first, each a stand pull from the ledge stand before group 8 (leg 1 seq 22 and 24, lanes
-- 801348350/801348210), so group 8 (seq 26) is pulled with both lanes dead and group 14 keeps its two remaining units (seq 34).
-- On Kromcrush's floor the stand 512.0 559.0 28.0 makes groups 6+7 one stand pull (leg 3 seq 13) and group 9 a stand pull
-- from seq 17.
--
-- Idempotent: leg 1 seq >= 22 and leg 3 seq 12, 13 and 18 are deleted and written again with literal values; never edit this
-- file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` >= 22;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` >= 22;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` = 12;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` = 13;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` = 18;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` = 12;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` = 13;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` = 18;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 22, 'pull', 0, 417.936, 301.971, 11.209, 5.0, 0, 30, 8192, 0, '11441', 'pull group 11 first: the patrol Brute 20134835 (lane 801348350, 20.1 yd from the stand), stand pull from seq 21, patrols first (dmn-r10a-1817)', 0),
('dire_maul_north', 1, 23, 'move', 0, 420.0, 322.0, 15.238, 0, 0, 0, 0, 0, '', 'pull stand for the second patrol Brute (group 8''s ledge stand)', 0),
('dire_maul_north', 1, 24, 'pull', 0, 421.079, 298.05, 11.199, 5.0, 0, 30, 8192, 0, '11441', 'patrol Brute 20134821 of pull group 14 (lane 801348210, 23.9 yd from the stand), stand pull from seq 23, patrols first (dmn-r10a-1817)', 0),
('dire_maul_north', 1, 25, 'move', 0, 420.0, 322.0, 15.238, 0, 0, 0, 0, 0, '', 'pull group 8 stand: courtyard north edge, 20.1/23.9/25.9 yd off the lanes 801348350/801348210/802016150 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 26, 'pull', 0, 442.33, 303.07, 11.2, 16.38, 0, 30, 8192, 0, '11441,13036', 'pull group 8; stand pull from seq 25 (both courtyard lane Brutes dead)', 0),
('dire_maul_north', 1, 27, 'move', 0, 423.467, 280.533, 11.238, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 28, 'move', 0, 422.133, 277.333, 13.105, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 29, 'pull', 0, 412.0, 245.51, 11.21, 6.0, 0, 0, 0, 0, '11441', 'pull group 9', 0),
('dire_maul_north', 1, 30, 'move', 0, 384.0, 256.0, 11.505, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 31, 'pull', 0, 357.22, 267.02, 11.2, 6.0, 0, 0, 0, 0, '11441', 'pull group 10', 0),
('dire_maul_north', 1, 32, 'pull', 0, 327.38, 299.49, 11.26, 12.1, 0, 0, 0, 0, '11444,11441', 'pull group 12', 0),
('dire_maul_north', 1, 33, 'pull', 0, 345.73, 212.58, 11.29, 11.61, 0, 0, 0, 0, '11441,11444', 'pull group 13', 0),
('dire_maul_north', 1, 34, 'pull', 0, 419.91, 205.62, 11.27, 9.37, 0, 0, 0, 0, '11444', 'pull group 14 (its patrol Brute died at seq 24)', 0),
('dire_maul_north', 1, 35, 'move', 0, 393.333, 196.533, 11.238, 0.0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 36, 'pull', 0, 406.28, 176.53, 2.87, 8.6, 0, 0, 0, 0, '11441,13036', 'pull group 15', 0),
('dire_maul_north', 1, 37, 'move', 0, 385, 168, 2.9, 0, 0, 0, 0, 0, '', 'pull group 16 stand: north of the pack, 23.5 yd from its Mage-Lord, 59.5 yd from pull group 17 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 38, 'pull', 0, 383.35, 138.78, -1.45, 7.28, 0, 30, 8192, 0, '11441,11444', 'pull group 16; stand pull from seq 34 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 39, 'pull', 0, 392.97, 105.68, -3.87, 5.14, 0, 0, 0, 0, '11441,13036', 'pull group 17', 0),
('dire_maul_north', 1, 40, 'pull', 0, 327.26, 130.01, -2.93, 8.18, 0, 0, 0, 0, '11441,11444', 'pull group 19', 0),
('dire_maul_north', 1, 41, 'pull', 0, 310.75, 180.33, 2.87, 11.97, 0, 0, 0, 0, '11441,13036', 'pull group 20', 0),
('dire_maul_north', 1, 42, 'pull', 0, 273.01, 195.12, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 21', 0),
('dire_maul_north', 1, 43, 'pull', 0, 280.53, 204.35, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 22', 0),
('dire_maul_north', 1, 44, 'move', 0, 282.133, 211.467, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 45, 'move', 0, 282.4, 213.333, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 46, 'move', 0, 282.667, 228.8, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 47, 'pull', 0, 281.88, 257.99, 2.94, 5, 0, 0, 0, 0, '11441', 'pull group 23', 0),
('dire_maul_north', 1, 48, 'pull', 0, 298.7, 273.23, 2.87, 11.27, 0, 0, 0, 0, '11441,13036', 'pull group 24', 0),
('dire_maul_north', 1, 49, 'pull', 0, 288.66, 317.85, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 25', 0),
('dire_maul_north', 1, 50, 'pull', 0, 279.31, 325.27, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 26', 0),
('dire_maul_north', 1, 51, 'pull', 0, 326.77, 355.72, 2.87, 7.57, 0, 0, 0, 0, '11441,13036', 'pull group 27', 0),
('dire_maul_north', 1, 52, 'boss', 14321, 384.67, 341.272, 2.864, 0, 0, 0, 0, 0, '', 'boss', 0),
('dire_maul_north', 3, 12, 'move', 0, 512.0, 559.0, 28.0, 0, 0, 0, 0, 0, '', 'pull stand for groups 6+7: 25.2/28.8 yd from the Reavers 20302374/20302373, 35.6 yd from the Warlock 20134902, 38.0 yd from group 8 (dmn-r10a-1817)', 0),
('dire_maul_north', 3, 13, 'pull', 0, 485.35, 559.46, 27.91, 11.5, 0, 30, 8192, 0, '11450,11448', 'pull groups 6+7 (two Reavers and the Warlock 10.4 yd off them: one fight); stand pull from seq 12 (dmn-r10a-1817)', 0),
('dire_maul_north', 3, 18, 'pull', 0, 563.23, 480.03, 29.49, 10.21, 0, 30, 8192, 0, '11448,11450', 'pull group 9; stand pull from seq 17 (533.36 482.79: 27.1/30.3 yd from its Reavers, 35.0 from the Warlock; dmn-r10a-1817)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 22, 0, 11441, 350.716, 306.468, 11.207, 'pack', ''),
('dire_maul_north', 1, 22, 1, 11441, 358.645, 306.02, 11.212, 'patrol', ''),
('dire_maul_north', 1, 24, 0, 11441, 420.708, 212.934, 11.215, 'pack', ''),
('dire_maul_north', 1, 26, 0, 11441, 445.91, 312.81, 11.2, 'pack', ''),
('dire_maul_north', 1, 26, 1, 13036, 449.235, 303.397, 11.203, 'pack', ''),
('dire_maul_north', 1, 26, 2, 13036, 444.306, 309.411, 11.203, 'pack', ''),
('dire_maul_north', 1, 26, 3, 13036, 442.473, 301.87, 11.203, 'pack', ''),
('dire_maul_north', 1, 26, 4, 13036, 442.294, 294.801, 11.203, 'pack', ''),
('dire_maul_north', 1, 26, 5, 13036, 435.138, 301.784, 11.203, 'pack', ''),
('dire_maul_north', 1, 26, 6, 11441, 436.962, 297.392, 11.203, 'pack', ''),
('dire_maul_north', 1, 26, 7, 11441, 436.962, 297.392, 11.203, 'patrol', ''),
('dire_maul_north', 1, 26, 8, 13036, 436.962, 297.392, 11.203, 'patrol', ''),
('dire_maul_north', 1, 29, 0, 11441, 412.003, 245.51, 11.207, 'pack', ''),
('dire_maul_north', 1, 29, 1, 11441, 412.003, 245.51, 11.207, 'patrol', ''),
('dire_maul_north', 1, 31, 0, 11441, 357.218, 267.025, 11.205, 'pack', ''),
('dire_maul_north', 1, 31, 1, 11441, 357.218, 267.025, 11.205, 'patrol', ''),
('dire_maul_north', 1, 32, 0, 11444, 324.012, 296.401, 11.29, 'pack', ''),
('dire_maul_north', 1, 32, 1, 11444, 325.699, 305.354, 11.286, 'pack', ''),
('dire_maul_north', 1, 32, 2, 11441, 332.414, 296.704, 11.204, 'pack', ''),
('dire_maul_north', 1, 32, 3, 11441, 332.414, 296.704, 11.204, 'patrol', ''),
('dire_maul_north', 1, 32, 4, 11444, 332.414, 296.704, 11.204, 'patrol', ''),
('dire_maul_north', 1, 33, 0, 11441, 352.292, 219.206, 11.287, 'pack', ''),
('dire_maul_north', 1, 33, 1, 11441, 338.808, 208.337, 11.287, 'pack', ''),
('dire_maul_north', 1, 33, 2, 11444, 341.384, 219.696, 11.287, 'pack', ''),
('dire_maul_north', 1, 33, 3, 11444, 350.451, 203.075, 11.293, 'pack', ''),
('dire_maul_north', 1, 34, 0, 11444, 413.308, 200.467, 11.298, 'pack', ''),
('dire_maul_north', 1, 34, 1, 11444, 425.703, 203.455, 11.29, 'pack', ''),
('dire_maul_north', 1, 36, 0, 11441, 404.442, 180.283, 2.935, 'pack', ''),
('dire_maul_north', 1, 36, 1, 13036, 410.639, 177.99, 2.853, 'pack', ''),
('dire_maul_north', 1, 36, 2, 13036, 402.419, 174.723, 2.853, 'pack', ''),
('dire_maul_north', 1, 36, 3, 13036, 407.62, 173.121, 2.853, 'pack', ''),
('dire_maul_north', 1, 38, 0, 11441, 387.546, 135.562, -2.5, 'pack', ''),
('dire_maul_north', 1, 38, 1, 11441, 378.439, 136.133, -2.501, 'pack', ''),
('dire_maul_north', 1, 38, 2, 11444, 384.076, 144.653, 0.655, 'pack', ''),
('dire_maul_north', 1, 39, 0, 11441, 391.712, 102.586, -3.804, 'pack', ''),
('dire_maul_north', 1, 39, 1, 13036, 395.594, 103.891, -3.887, 'pack', ''),
('dire_maul_north', 1, 39, 2, 13036, 393.876, 107.094, -3.887, 'pack', ''),
('dire_maul_north', 1, 39, 3, 13036, 390.69, 109.13, -3.887, 'pack', ''),
('dire_maul_north', 1, 40, 0, 11441, 321.913, 132.877, -2.499, 'pack', ''),
('dire_maul_north', 1, 40, 1, 11441, 325.94, 124.511, -3.804, 'pack', ''),
('dire_maul_north', 1, 40, 2, 11444, 333.932, 132.645, -2.5, 'pack', ''),
('dire_maul_north', 1, 41, 0, 11441, 312.086, 182.917, 2.936, 'pack', ''),
('dire_maul_north', 1, 41, 1, 13036, 303.33, 183.25, 2.85, 'pack', ''),
('dire_maul_north', 1, 41, 2, 13036, 308.98, 175.87, 2.85, 'pack', ''),
('dire_maul_north', 1, 41, 3, 13036, 318.6, 179.27, 2.85, 'pack', ''),
('dire_maul_north', 1, 42, 0, 11444, 273.006, 195.121, 2.936, 'pack', ''),
('dire_maul_north', 1, 43, 0, 11444, 280.528, 204.355, 2.936, 'pack', ''),
('dire_maul_north', 1, 47, 0, 11441, 281.884, 257.988, 2.936, 'pack', ''),
('dire_maul_north', 1, 48, 0, 11441, 292.932, 264.732, 2.95, 'pack', ''),
('dire_maul_north', 1, 48, 1, 13036, 299.912, 276.547, 2.849, 'pack', ''),
('dire_maul_north', 1, 48, 2, 13036, 298.215, 272.371, 2.848, 'pack', ''),
('dire_maul_north', 1, 48, 3, 13036, 303.761, 279.273, 2.851, 'pack', ''),
('dire_maul_north', 1, 49, 0, 11444, 288.657, 317.849, 2.936, 'pack', ''),
('dire_maul_north', 1, 50, 0, 11444, 279.307, 325.271, 2.936, 'pack', ''),
('dire_maul_north', 1, 51, 0, 11441, 326.912, 360.968, 2.936, 'pack', ''),
('dire_maul_north', 1, 51, 1, 13036, 325.609, 351.804, 2.853, 'pack', ''),
('dire_maul_north', 1, 51, 2, 13036, 333.273, 354.774, 2.852, 'pack', ''),
('dire_maul_north', 1, 51, 3, 13036, 321.282, 355.346, 2.852, 'pack', ''),
('dire_maul_north', 1, 52, 0, 14321, 385.594, 316.105, 11.221, 'boss', ''),
('dire_maul_north', 3, 13, 0, 11450, 483.424, 555.2, 27.912, 'pack', ''),
('dire_maul_north', 3, 13, 1, 11450, 487.285, 563.714, 27.912, 'pack', ''),
('dire_maul_north', 3, 13, 2, 11448, 476.998, 565.548, 27.998, 'pack', ''),
('dire_maul_north', 3, 18, 0, 11448, 568.204, 479.525, 29.547, 'pack', ''),
('dire_maul_north', 3, 18, 1, 11450, 563.17, 488.312, 29.463, 'pack', ''),
('dire_maul_north', 3, 18, 2, 11450, 558.31, 472.244, 29.464, 'pack', '');
COMMIT;
