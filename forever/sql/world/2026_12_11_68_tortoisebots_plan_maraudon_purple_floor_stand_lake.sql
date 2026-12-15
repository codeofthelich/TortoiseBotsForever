-- Maraudon (purple) leg 0, live run marap-full6-1240 (2026-12-11, level 48, until step 1157 of 1512): the patrol of lane 800543360
-- never came into shot from its stand on the ledge above the basin (step 221 paused after 69 s; every sample said out of sight, the
-- stand 810.777 -253.192 -60.538 is 14 yd above the basin floor and the ledge lip hides it), and after the resume the plain fallback
-- re-pulled the pair mid-lane: Mgwar died at 821.8 -223.5 -75.9 and Mgrog at 819.9 -217.0, 17-22 yd from the group 235 pack and 23 yd
-- from the living 12224, which the lane passes 10.9 yd from. The plan now pulls 12224 first from its own stand (38 yd from the lane,
-- safe with the patrol alive), then walks back to the floor stand F 807.000 -224.000 -76.360, and pulls the patrol from there: 17.5 yd
-- from its lap node 820.605 -234.961 -74.672 and 35.4 yd 3D from every unit of group 235.
-- Probe lines (map 349, the server's v16 mmaps, `forever path-check --server-filter`, from = to = the point for the snaps):
--   snap 807.000 -224.000 -75.800: complete, start -> mesh 807.00 -224.00 -76.36 (off 0.56)
--   snap 806.000 -222.000 -76.000: complete, start -> mesh 806.00 -222.00 -76.39 (off 0.39)
--   snap 804.000 -220.000 -76.200: complete, start -> mesh 804.00 -220.00 -76.35 (off 0.15)
--   snap 805.547 -197.525 -76.390: complete, start -> mesh 805.55 -197.52 -76.39 (off 0.00)
--   hop 805.547 -197.525 -76.390 -> 807.000 -224.000 -75.800: complete, 26.5 yd (straight line 26.9 yd)
--   hop 807.000 -224.000 -75.800 -> 820.605 -234.961 -74.672: complete, 17.7 yd
-- Leg 3 seq 250-252 and leg 4 seq 31-33 detoured into the lake to pull two Thessala Hydra 12207 spawns that stand on the lake floor
-- (z -207/-209 and -205/-206, 10+ yd under the surface): with swim off a walk cannot reach them (step 1157 paused twice: "way
-- crosses or ends in liquid", wade hop depth 9.9 yd), and unpulled they join nothing on any other storey. Both detours become the
-- shore point they started from.
-- Idempotent; never edit this file once applied; add a newer migration.
-- maraudon_purple: map 349, 6 legs, 1513 steps, 135 pull groups, 393 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 217;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 218;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 219;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 220;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 221;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 222;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 223;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 224;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 225;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 226;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 227;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 228;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 229;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 230;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 231;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 232;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 233;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 234;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 3 AND `seq` = 250;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 3 AND `seq` = 251;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 3 AND `seq` = 252;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 4 AND `seq` = 31;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 4 AND `seq` = 32;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 4 AND `seq` = 33;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 217;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 218;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 219;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 220;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 221;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 222;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 223;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 224;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 225;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 226;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 227;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 228;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 229;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 230;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 231;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 232;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 233;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 234;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 235;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 3 AND `seq` = 250;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 3 AND `seq` = 251;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 3 AND `seq` = 252;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 4 AND `seq` = 31;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 4 AND `seq` = 32;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 4 AND `seq` = 33;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('maraudon_purple', 0, 217, 'move', 0, 789.333, -213.333, -64.928, 0.000, 0, 0, 0, 0, '', 'approach path'),
('maraudon_purple', 0, 218, 'move', 0, 787.467, -208.800, -64.928, 0.000, 0, 0, 0, 0, '', 'approach path'),
('maraudon_purple', 0, 219, 'move', 0, 784.907, -201.546, -68.128, 0.000, 0, 0, 0, 0, '', 'approach path'),
('maraudon_purple', 0, 220, 'rest', 0, 784.907, -201.546, -68.128, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines before the pull (no fight forward past the stand)'),
('maraudon_purple', 0, 221, 'move', 0, 784.907, -201.546, -68.128, 0.000, 0, 0, 0, 0, '', 'pull stand'),
('maraudon_purple', 0, 222, 'pull', 0, 804.199, -200.599, -77.066, 5.000, 0, 0, 8192, 0, '12224', 'pull 12224 pack (1) from a stand'),
('maraudon_purple', 0, 223, 'move', 0, 784.267, -199.733, -68.928, 0.000, 0, 0, 0, 0, '', 'approach path'),
('maraudon_purple', 0, 224, 'move', 0, 784.533, -198.133, -69.728, 0.000, 0, 0, 0, 0, '', 'approach path'),
('maraudon_purple', 0, 225, 'move', 0, 788.267, -192.000, -72.928, 0.000, 0, 0, 0, 0, '', 'approach path'),
('maraudon_purple', 0, 226, 'move', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 0, 0, '', 'approach path'),
('maraudon_purple', 0, 227, 'rest', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 0, 0, '', 'rest to the ordinary lines first, 39 yd from lane 800543360'),
('maraudon_purple', 0, 228, 'rest', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines before the patrol pull (no fight forward past the stand)'),
('maraudon_purple', 0, 229, 'move', 0, 807.000, -224.000, -76.360, 0.000, 0, 0, 0, 0, '', 'pull stand'),
('maraudon_purple', 0, 230, 'pull', 0, 820.605, -234.961, -74.672, 5.000, 0, 0, 8192, 0, '12221', 'pull patrol (path 800543360) from the basin floor stand F (17.5 yd from its lap node, 31.7 yd from group 235, 12224 dead) (marap-full6-1240 step 221: the ledge stand 810.8 -253.2 never saw the floor, and the plain fallback fought next to group 235)'),
('maraudon_purple', 0, 231, 'wait_clear', 0, 807.000, -224.000, -76.360, 10.000, 0, 0, 0, 300, '', 'wait for the patrol (path 800543360): two laps'),
('maraudon_purple', 0, 232, 'move', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 0, 0, '', 'approach path'),
('maraudon_purple', 0, 233, 'rest', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines before the pull (no fight forward past the stand)'),
('maraudon_purple', 0, 234, 'move', 0, 805.547, -197.525, -76.390, 0.000, 0, 0, 0, 0, '', 'pull stand'),
('maraudon_purple', 3, 250, 'move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', 'shore point: the lake detour to hydra groups 14/15 (12207 on the lake floor, z -207/-209) dropped, a walk cannot reach them with swim off (marap-full6-1240 step 1157: way crosses liquid, depth 9.9 yd)'),
('maraudon_purple', 3, 251, 'move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', 'shore point: the lake detour to hydra groups 14/15 (12207 on the lake floor, z -207/-209) dropped, a walk cannot reach them with swim off (marap-full6-1240 step 1157: way crosses liquid, depth 9.9 yd)'),
('maraudon_purple', 3, 252, 'move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', 'shore point: the lake detour to hydra groups 14/15 (12207 on the lake floor, z -207/-209) dropped, a walk cannot reach them with swim off (marap-full6-1240 step 1157: way crosses liquid, depth 9.9 yd)'),
('maraudon_purple', 4, 31, 'move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', 'shore point: the lake detour to hydra groups 3/4 (12207 on the lake floor, z -205/-206) dropped, a walk cannot reach them with swim off (marap-full6-1240 step 1157: way crosses liquid, depth 9.9 yd)'),
('maraudon_purple', 4, 32, 'move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', 'shore point: the lake detour to hydra groups 3/4 (12207 on the lake floor, z -205/-206) dropped, a walk cannot reach them with swim off (marap-full6-1240 step 1157: way crosses liquid, depth 9.9 yd)'),
('maraudon_purple', 4, 33, 'move', 0, -23.200, -430.933, -194.795, 0.000, 0, 0, 0, 0, '', 'shore point: the lake detour to hydra groups 3/4 (12207 on the lake floor, z -205/-206) dropped, a walk cannot reach them with swim off (marap-full6-1240 step 1157: way crosses liquid, depth 9.9 yd)');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('maraudon_purple', 0, 222, 0, 12224, 804.199, -200.599, -77.066, 'pack', ''),
('maraudon_purple', 0, 230, 0, 12221, 822.136, -234.405, -74.588, 'pack', ''),
('maraudon_purple', 0, 230, 1, 12221, 817.915, -237.508, -74.518, 'pack', ''),
('maraudon_purple', 0, 235, 0, 12221, 830.777, -197.865, -74.758, 'pack', ''),
('maraudon_purple', 0, 235, 1, 12221, 844.032, -203.739, -76.285, 'pack', ''),
('maraudon_purple', 0, 235, 2, 12221, 840.053, -208.914, -75.575, 'pack', ''),
('maraudon_purple', 0, 235, 3, 12221, 837.412, -199.512, -75.097, 'pack', ''),
('maraudon_purple', 0, 235, 4, 12221, 833.022, -205.855, -74.772, 'pack', '');
COMMIT;
