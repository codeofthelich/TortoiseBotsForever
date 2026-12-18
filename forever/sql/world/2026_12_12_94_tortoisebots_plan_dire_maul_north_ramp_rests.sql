-- dire_maul_north: map 429, 5 legs, 186 steps, 73 pull groups, 235 unit rows
--
-- The live run dmn-r14a-1018 (level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1, from global 71) pulled the ledge-edge Brutes'
-- stand pulls half-healed. Global 91 (the Brute 20134835 from S2b 393.3 324.0 8.17) pulled after a 337 s patrol wait and fought
-- at "party min 64 %"; the rogue ran 60 yd east and died to a group-8 Gordok Mastiff at 455.3 319.0. Global 93 (the Brute
-- 20134821 from T 393.333 320.0 9.905) pulled 4 s after a raise at "party min 64 %": the stand held 20 s, the member-hit release
-- took the fight down onto the ledge, five Brute formations (0x0e, 0x17, 0x1a, 0x1b, 0x43) and two Mage-Lords joined, and the
-- party wiped (18 deaths, 2 back-off pauses).
--
-- The fix: a full rest at S2b before each of the three remaining ledge-edge Brute stand pulls, with the 4.4 yd hop up to T and
-- back down between them. The ledge edge carries five live laps after the Brute 20134835 dies: S2b is 26.0 / 27.9 / 27.3 yd
-- from lanes 801348210 / 802016150 / 802016170 and 39.8 / 40.0 yd from the ring Brutes' 802016190 / 802016210, where T is
-- 21.9 / 23.8 / 23.1 yd from the first three. Seq 25 needs no move: seq 24 is a stand pull from S2b.
--   | new seq | row | from the plan before this file |
--   | 25 | rest at S2b, flags 1048576, before the Brute 20134821 | new |
--   | 26 | the move to T | old 25 |
--   | 27 | stand pull of the Brute 20134821 | old 26 |
--   | 28 | move back down to S2b | new |
--   | 29 | rest at S2b, flags 1048576, before the Brute 20201615 | new |
--   | 30 | the move to T | old 27 |
--   | 31 | stand pull of the Brute 20201615 | old 28 |
--   | 32 | move back down to S2b | new |
--   | 33 | rest at S2b, flags 1048576, before the Brute 20201617 | new |
--   | 34 | the move to T | old 29 |
--   | 35 | stand pull of the Brute 20201617 | old 30 |
--   | 36-66 | the old seq 31-61, every column but seq unchanged (+5), their unit rows likewise | old 31-61 |
--
-- Idempotent: leg 1 unit rows and step rows from seq 25 are deleted and inserted again in one transaction; never edit
-- this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` >= 25;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` >= 25;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 25, 'rest', 0, 393.300, 324.000, 8.170, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at S2b before the Brute 20134821 (dmn-r14a-1018: pulled 4 s after a raise at party min 64 %); 26.0+ yd from every live edge lap', 0),
('dire_maul_north', 1, 26, 'move', 0, 393.333, 320.000, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand for the three other ledge-edge Brutes, 1.7 yd above the old 393.3 324.0 that saw none of the y 296-298 edge (dmn-r13a-0713): 21.8/23.7/23.1 yd from lanes 801348210/802016150/802016170', 0),
('dire_maul_north', 1, 27, 'pull', 0, 393.205, 298.152, 11.209, 5, 0, 30, 16785408, 0, '11441', 'ledge-edge Brute 20134821 (lane 801348210, 17.3 yd from the ramp top); stand pull from seq 25 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 28, 'move', 0, 393.300, 324.000, 8.170, 0, 0, 0, 0, 0, '', 'back down to S2b for the rest (T is 21.9-23.8 yd from three live edge laps)', 0),
('dire_maul_north', 1, 29, 'rest', 0, 393.300, 324.000, 8.170, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at S2b before the Brute 20201615', 0),
('dire_maul_north', 1, 30, 'move', 0, 393.333, 320.000, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand for the Brute 20201615', 0),
('dire_maul_north', 1, 31, 'pull', 0, 393.103, 296.272, 11.203, 5, 0, 30, 16785408, 0, '11441', 'ledge-edge Brute 20201615 (lane 802016150, 19.2 yd from the ramp top; was in group 12); stand pull from seq 27 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 32, 'move', 0, 393.300, 324.000, 8.170, 0, 0, 0, 0, 0, '', 'back down to S2b for the rest (T is 21.9-23.8 yd from three live edge laps)', 0),
('dire_maul_north', 1, 33, 'rest', 0, 393.300, 324.000, 8.170, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at S2b before the Brute 20201617', 0),
('dire_maul_north', 1, 34, 'move', 0, 393.333, 320.000, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand for the Brute 20201617', 0),
('dire_maul_north', 1, 35, 'pull', 0, 393.602, 296.909, 11.203, 5, 0, 30, 16785408, 0, '11441', 'ledge-edge Brute 20201617 (lane 802016170, 18.6 yd from the ramp top; group 8''s patrol), shot on the north edge 29+ yd from its pack; stand pull from seq 29 (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 36, 'rest', 0, 393.333, 320.000, 9.905, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before group 8 (four ledge-edge Brutes dead)', 0),
('dire_maul_north', 1, 37, 'move', 0, 393.333, 320.000, 9.905, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 38, 'move', 0, 393.600, 315.467, 11.238, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 39, 'move', 0, 420.000, 322.000, 15.238, 0, 0, 0, 0, 0, '', 'pull group 8 stand: 25.2 yd from its pack, every courtyard lane dead (dmn-r11a-0324)', 0),
('dire_maul_north', 1, 40, 'pull', 0, 442.330, 303.070, 11.200, 16.38, 0, 30, 8192, 0, '11441,13036', 'pull group 8; stand pull from seq 34 (all four ledge-edge Brutes dead)', 0),
('dire_maul_north', 1, 41, 'move', 0, 423.467, 280.533, 11.238, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 42, 'move', 0, 422.133, 277.333, 13.105, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 43, 'pull', 0, 412.000, 245.510, 11.210, 6, 0, 0, 0, 0, '11441', 'pull group 9', 0),
('dire_maul_north', 1, 44, 'move', 0, 384.000, 256.000, 11.505, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 45, 'pull', 0, 357.220, 267.020, 11.200, 6, 0, 0, 0, 0, '11441', 'pull group 10', 0),
('dire_maul_north', 1, 46, 'pull', 0, 327.380, 299.490, 11.260, 12.1, 0, 0, 0, 0, '11444,11441', 'pull group 12', 0),
('dire_maul_north', 1, 47, 'pull', 0, 345.730, 212.580, 11.290, 11.61, 0, 0, 0, 0, '11441,11444', 'pull group 13', 0),
('dire_maul_north', 1, 48, 'pull', 0, 419.910, 205.620, 11.270, 9.37, 0, 0, 0, 0, '11444', 'pull group 14 (its patrol Brute died at seq 24)', 0),
('dire_maul_north', 1, 49, 'move', 0, 393.333, 196.533, 11.238, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 50, 'pull', 0, 406.280, 176.530, 2.870, 8.6, 0, 0, 0, 0, '11441,13036', 'pull group 15', 0),
('dire_maul_north', 1, 51, 'move', 0, 385.000, 168.000, 2.900, 0, 0, 0, 0, 0, '', 'pull group 16 stand: north of the pack, 23.5 yd from its Mage-Lord, 59.5 yd from pull group 17 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 52, 'pull', 0, 383.350, 138.780, -1.450, 7.28, 0, 30, 8192, 0, '11441,11444', 'pull group 16; stand pull from seq 34 (dmn-full1-1349)', 0),
('dire_maul_north', 1, 53, 'pull', 0, 392.970, 105.680, -3.870, 5.14, 0, 0, 0, 0, '11441,13036', 'pull group 17', 0),
('dire_maul_north', 1, 54, 'pull', 0, 327.260, 130.010, -2.930, 8.18, 0, 0, 0, 0, '11441,11444', 'pull group 19', 0),
('dire_maul_north', 1, 55, 'pull', 0, 310.750, 180.330, 2.870, 11.97, 0, 0, 0, 0, '11441,13036', 'pull group 20', 0),
('dire_maul_north', 1, 56, 'pull', 0, 273.010, 195.120, 2.940, 5, 0, 0, 0, 0, '11444', 'pull group 21', 0),
('dire_maul_north', 1, 57, 'pull', 0, 280.530, 204.350, 2.940, 5, 0, 0, 0, 0, '11444', 'pull group 22', 0),
('dire_maul_north', 1, 58, 'move', 0, 282.133, 211.467, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 59, 'move', 0, 282.400, 213.333, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 60, 'move', 0, 282.667, 228.800, 2.971, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 1, 61, 'pull', 0, 281.880, 257.990, 2.940, 5, 0, 0, 0, 0, '11441', 'pull group 23', 0),
('dire_maul_north', 1, 62, 'pull', 0, 298.700, 273.230, 2.870, 11.27, 0, 0, 0, 0, '11441,13036', 'pull group 24', 0),
('dire_maul_north', 1, 63, 'pull', 0, 288.660, 317.850, 2.940, 5, 0, 0, 0, 0, '11444', 'pull group 25', 0),
('dire_maul_north', 1, 64, 'pull', 0, 279.310, 325.270, 2.940, 5, 0, 0, 0, 0, '11444', 'pull group 26', 0),
('dire_maul_north', 1, 65, 'pull', 0, 326.770, 355.720, 2.870, 7.57, 0, 0, 0, 0, '11441,13036', 'pull group 27', 0),
('dire_maul_north', 1, 66, 'boss', 14321, 384.670, 341.272, 2.864, 0, 0, 0, 0, 0, '', 'boss', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 27, 0, 11441, 420.708, 212.934, 11.215, 'pack', ''),
('dire_maul_north', 1, 31, 0, 11441, 332.414, 296.704, 11.204, 'pack', ''),
('dire_maul_north', 1, 35, 0, 11441, 436.962, 297.392, 11.203, 'pack', ''),
('dire_maul_north', 1, 40, 0, 11441, 445.910, 312.810, 11.200, 'pack', ''),
('dire_maul_north', 1, 40, 1, 13036, 449.235, 303.397, 11.203, 'pack', ''),
('dire_maul_north', 1, 40, 2, 13036, 444.306, 309.411, 11.203, 'pack', ''),
('dire_maul_north', 1, 40, 3, 13036, 442.473, 301.870, 11.203, 'pack', ''),
('dire_maul_north', 1, 40, 4, 13036, 442.294, 294.801, 11.203, 'pack', ''),
('dire_maul_north', 1, 40, 5, 13036, 435.138, 301.784, 11.203, 'pack', ''),
('dire_maul_north', 1, 43, 0, 11441, 412.003, 245.510, 11.207, 'pack', ''),
('dire_maul_north', 1, 43, 1, 11441, 412.003, 245.510, 11.207, 'patrol', ''),
('dire_maul_north', 1, 45, 0, 11441, 357.218, 267.025, 11.205, 'pack', ''),
('dire_maul_north', 1, 45, 1, 11441, 357.218, 267.025, 11.205, 'patrol', ''),
('dire_maul_north', 1, 46, 0, 11444, 324.012, 296.401, 11.290, 'pack', ''),
('dire_maul_north', 1, 46, 1, 11444, 325.699, 305.354, 11.286, 'pack', ''),
('dire_maul_north', 1, 47, 0, 11441, 352.292, 219.206, 11.287, 'pack', ''),
('dire_maul_north', 1, 47, 1, 11441, 338.808, 208.337, 11.287, 'pack', ''),
('dire_maul_north', 1, 47, 2, 11444, 341.384, 219.696, 11.287, 'pack', ''),
('dire_maul_north', 1, 47, 3, 11444, 350.451, 203.075, 11.293, 'pack', ''),
('dire_maul_north', 1, 48, 0, 11444, 413.308, 200.467, 11.298, 'pack', ''),
('dire_maul_north', 1, 48, 1, 11444, 425.703, 203.455, 11.290, 'pack', ''),
('dire_maul_north', 1, 50, 0, 11441, 404.442, 180.283, 2.935, 'pack', ''),
('dire_maul_north', 1, 50, 1, 13036, 410.639, 177.990, 2.853, 'pack', ''),
('dire_maul_north', 1, 50, 2, 13036, 402.419, 174.723, 2.853, 'pack', ''),
('dire_maul_north', 1, 50, 3, 13036, 407.620, 173.121, 2.853, 'pack', ''),
('dire_maul_north', 1, 52, 0, 11441, 387.546, 135.562, -2.500, 'pack', ''),
('dire_maul_north', 1, 52, 1, 11441, 378.439, 136.133, -2.501, 'pack', ''),
('dire_maul_north', 1, 52, 2, 11444, 384.076, 144.653, 0.655, 'pack', ''),
('dire_maul_north', 1, 53, 0, 11441, 391.712, 102.586, -3.804, 'pack', ''),
('dire_maul_north', 1, 53, 1, 13036, 395.594, 103.891, -3.887, 'pack', ''),
('dire_maul_north', 1, 53, 2, 13036, 393.876, 107.094, -3.887, 'pack', ''),
('dire_maul_north', 1, 53, 3, 13036, 390.690, 109.130, -3.887, 'pack', ''),
('dire_maul_north', 1, 54, 0, 11441, 321.913, 132.877, -2.499, 'pack', ''),
('dire_maul_north', 1, 54, 1, 11441, 325.940, 124.511, -3.804, 'pack', ''),
('dire_maul_north', 1, 54, 2, 11444, 333.932, 132.645, -2.500, 'pack', ''),
('dire_maul_north', 1, 55, 0, 11441, 312.086, 182.917, 2.936, 'pack', ''),
('dire_maul_north', 1, 55, 1, 13036, 303.330, 183.250, 2.850, 'pack', ''),
('dire_maul_north', 1, 55, 2, 13036, 308.980, 175.870, 2.850, 'pack', ''),
('dire_maul_north', 1, 55, 3, 13036, 318.600, 179.270, 2.850, 'pack', ''),
('dire_maul_north', 1, 56, 0, 11444, 273.006, 195.121, 2.936, 'pack', ''),
('dire_maul_north', 1, 57, 0, 11444, 280.528, 204.355, 2.936, 'pack', ''),
('dire_maul_north', 1, 61, 0, 11441, 281.884, 257.988, 2.936, 'pack', ''),
('dire_maul_north', 1, 62, 0, 11441, 292.932, 264.732, 2.950, 'pack', ''),
('dire_maul_north', 1, 62, 1, 13036, 299.912, 276.547, 2.849, 'pack', ''),
('dire_maul_north', 1, 62, 2, 13036, 298.215, 272.371, 2.848, 'pack', ''),
('dire_maul_north', 1, 62, 3, 13036, 303.761, 279.273, 2.851, 'pack', ''),
('dire_maul_north', 1, 63, 0, 11444, 288.657, 317.849, 2.936, 'pack', ''),
('dire_maul_north', 1, 64, 0, 11444, 279.307, 325.271, 2.936, 'pack', ''),
('dire_maul_north', 1, 65, 0, 11441, 326.912, 360.968, 2.936, 'pack', ''),
('dire_maul_north', 1, 65, 1, 13036, 325.609, 351.804, 2.853, 'pack', ''),
('dire_maul_north', 1, 65, 2, 13036, 333.273, 354.774, 2.852, 'pack', ''),
('dire_maul_north', 1, 65, 3, 13036, 321.282, 355.346, 2.852, 'pack', '');
COMMIT;
