-- dire_maul_north: map 429, 5 legs, 167 steps, 69 pull groups, 240 unit rows (one step added: leg 1 seq 34)
--
-- The live run dmn-full1-1349 (2026-12-11, level 58) stopped at step 101 with four wipes. Step 89 (leg 1 seq 22, pull group 8,
-- a Brute and five Mastiffs plus the patrol Brute 20201617): the party was attacked on the stand 413.26 310.47 before the stand
-- pull went out, and four Brutes were in the fight: the stand sat 7.9, 12.4 and 14.3 yd from the patrol lanes 801348350,
-- 801348210 and 802016150. Step 101 (leg 1 seq 34, pull group 16, a plain pull): the fight spread 17 yd south of the pack and
-- pull group 17 (26.7 yd away) joined; three more wipes followed on the reset packs.
--
-- The fix: seq 21 (group 8's stand) moves to 420.0 322.0 15.238, 25.6 yd from the pack and 20.1 / 23.9 / 25.9 yd off those lanes.
-- A new move row at seq 34 (385.0 168.0 2.9, 23.5 yd north of group 16's Mage-Lord, 59.5 yd from group 17) is the stand of
-- group 16, now a stand pull at seq 35 (param 30, flag 8192); the rest of leg 1 moves one seq up.
--
-- Idempotent: seq 21 keyed by its old point; leg 1 seq >= 34 deleted and written again with literal values; never edit this
-- file once applied; add a newer migration.
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 420.000, `y` = 322.000, `z` = 15.238,
`comment` = 'pull group 8 stand: courtyard north edge, 20.1/23.9/25.9 yd off the lanes 801348350/801348210/802016150 (dmn-full1-1349)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 21 AND `kind` = 'move'
AND ABS(`x` - 413.26) < 0.01 AND ABS(`y` - 310.47) < 0.01;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` >= 34;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` >= 34;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 34, 'move', 0, 385, 168, 2.9, 0, 0, 0, 0, 0, '', 'pull group 16 stand: north of the pack, 23.5 yd from its Mage-Lord, 59.5 yd from pull group 17 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 35, 'pull', 0, 383.35, 138.78, -1.45, 7.28, 0, 30, 8192, 0, '11441,11444', 'pull group 16; stand pull from seq 34 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 36, 'pull', 0, 392.97, 105.68, -3.87, 5.14, 0, 0, 0, 0, '11441,13036', 'pull group 17', 0),
('dire_maul_north', 1, 37, 'pull', 0, 327.26, 130.01, -2.93, 8.18, 0, 0, 0, 0, '11441,11444', 'pull group 19', 0),
('dire_maul_north', 1, 38, 'pull', 0, 310.75, 180.33, 2.87, 11.97, 0, 0, 0, 0, '11441,13036', 'pull group 20', 0),
('dire_maul_north', 1, 39, 'pull', 0, 273.01, 195.12, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 21', 0),
('dire_maul_north', 1, 40, 'pull', 0, 280.53, 204.35, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 22', 0),
('dire_maul_north', 1, 41, 'move', 0, 282.133, 211.467, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 42, 'move', 0, 282.4, 213.333, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 43, 'move', 0, 282.667, 228.8, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 44, 'pull', 0, 281.88, 257.99, 2.94, 5, 0, 0, 0, 0, '11441', 'pull group 23', 0),
('dire_maul_north', 1, 45, 'pull', 0, 298.7, 273.23, 2.87, 11.27, 0, 0, 0, 0, '11441,13036', 'pull group 24', 0),
('dire_maul_north', 1, 46, 'pull', 0, 288.66, 317.85, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 25', 0),
('dire_maul_north', 1, 47, 'pull', 0, 279.31, 325.27, 2.94, 5, 0, 0, 0, 0, '11444', 'pull group 26', 0),
('dire_maul_north', 1, 48, 'pull', 0, 326.77, 355.72, 2.87, 7.57, 0, 0, 0, 0, '11441,13036', 'pull group 27', 0),
('dire_maul_north', 1, 49, 'boss', 14321, 384.67, 341.272, 2.864, 0, 0, 0, 0, 0, '', 'boss', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 35, 0, 11441, 387.546, 135.562, -2.5, 'pack', ''),
('dire_maul_north', 1, 35, 1, 11441, 378.439, 136.133, -2.501, 'pack', ''),
('dire_maul_north', 1, 35, 2, 11444, 384.076, 144.653, 0.655, 'pack', ''),
('dire_maul_north', 1, 36, 0, 11441, 391.712, 102.586, -3.804, 'pack', ''),
('dire_maul_north', 1, 36, 1, 13036, 395.594, 103.891, -3.887, 'pack', ''),
('dire_maul_north', 1, 36, 2, 13036, 393.876, 107.094, -3.887, 'pack', ''),
('dire_maul_north', 1, 36, 3, 13036, 390.69, 109.13, -3.887, 'pack', ''),
('dire_maul_north', 1, 37, 0, 11441, 321.913, 132.877, -2.499, 'pack', ''),
('dire_maul_north', 1, 37, 1, 11441, 325.94, 124.511, -3.804, 'pack', ''),
('dire_maul_north', 1, 37, 2, 11444, 333.932, 132.645, -2.5, 'pack', ''),
('dire_maul_north', 1, 38, 0, 11441, 312.086, 182.917, 2.936, 'pack', ''),
('dire_maul_north', 1, 38, 1, 13036, 303.33, 183.25, 2.85, 'pack', ''),
('dire_maul_north', 1, 38, 2, 13036, 308.98, 175.87, 2.85, 'pack', ''),
('dire_maul_north', 1, 38, 3, 13036, 318.6, 179.27, 2.85, 'pack', ''),
('dire_maul_north', 1, 39, 0, 11444, 273.006, 195.121, 2.936, 'pack', ''),
('dire_maul_north', 1, 40, 0, 11444, 280.528, 204.355, 2.936, 'pack', ''),
('dire_maul_north', 1, 44, 0, 11441, 281.884, 257.988, 2.936, 'pack', ''),
('dire_maul_north', 1, 45, 0, 11441, 292.932, 264.732, 2.95, 'pack', ''),
('dire_maul_north', 1, 45, 1, 13036, 299.912, 276.547, 2.849, 'pack', ''),
('dire_maul_north', 1, 45, 2, 13036, 298.215, 272.371, 2.848, 'pack', ''),
('dire_maul_north', 1, 45, 3, 13036, 303.761, 279.273, 2.851, 'pack', ''),
('dire_maul_north', 1, 46, 0, 11444, 288.657, 317.849, 2.936, 'pack', ''),
('dire_maul_north', 1, 47, 0, 11444, 279.307, 325.271, 2.936, 'pack', ''),
('dire_maul_north', 1, 48, 0, 11441, 326.912, 360.968, 2.936, 'pack', ''),
('dire_maul_north', 1, 48, 1, 13036, 325.609, 351.804, 2.853, 'pack', ''),
('dire_maul_north', 1, 48, 2, 13036, 333.273, 354.774, 2.852, 'pack', ''),
('dire_maul_north', 1, 48, 3, 13036, 321.282, 355.346, 2.852, 'pack', ''),
('dire_maul_north', 1, 49, 0, 14321, 385.594, 316.105, 11.221, 'boss', '');
COMMIT;
