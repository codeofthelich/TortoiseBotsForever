-- sunken_temple leg 1 (map 109), live run st-2-0053 (2026-12-08, level 52): the walk to the "pull group 16" step woke the pack
-- at -409..-386 88..99 (8319 x3 and a 5277, the pool that also spawns 5277/5283 there), which the plan pulled only at seq 426;
-- group 16's plain pull was then fought in the ground between group 17 and group 16, where 4 of 5 died to a 5277 joiner.
-- The pack is now pulled from a stand at seq 194 (25.3 yd from its nearest unit) before the walk passes it (seq 195); group 17
-- is pulled from seq 197's stand (seq 198) and group 16 from seq 199's stand (seq 200). No seq is inserted or renumbered; seq 426
-- becomes the move over its old point. Idempotent; never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 195;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 198;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 199;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 200;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 426;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 194;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 195;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 198;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 199;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 200;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'sunken_temple' AND `leg` = 1 AND `seq` = 426;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('sunken_temple', 1, 194, 'move', 0, -362.000, 99.500, -91.000, 0, 0, 0, 0, 0, '', 'stand for pull group 29'),
('sunken_temple', 1, 195, 'pull', 0, -397.910, 93.470, -90.990, 22.500, 0, 0, 8192, 0, '8319,5277,5283', 'pull group 29 (from its stand, before the walk passes it)'),
('sunken_temple', 1, 198, 'pull', 0, -426.430, 125.000, -91.410, 14.700, 0, 0, 8192, 0, '8319,5277', 'pull group 17 (from its stand)'),
('sunken_temple', 1, 199, 'move', 0, -428.000, 132.000, -91.300, 0, 0, 0, 0, 0, '', 'stand for pull group 16'),
('sunken_temple', 1, 200, 'pull', 0, -429.440, 161.150, -90.870, 18.800, 0, 0, 8192, 0, '5277,5283,5280', 'pull group 16 (from its stand)'),
('sunken_temple', 1, 426, 'move', 0, -397.910, 93.470, -90.990, 0, 0, 0, 0, 0, '', 'path (its pull moved to seq 195)');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('sunken_temple', 1, 195, 0, 8319, -397.851, 90.350, -90.826, 'pack', ''),
('sunken_temple', 1, 195, 1, 8319, -392.342, 98.328, -90.797, 'pack', ''),
('sunken_temple', 1, 195, 2, 8319, -404.799, 98.998, -91.012, 'pack', ''),
('sunken_temple', 1, 195, 3, 8319, -385.835, 91.106, -90.875, 'pack', ''),
('sunken_temple', 1, 195, 4, 8319, -409.042, 87.943, -91.196, 'pack', ''),
('sunken_temple', 1, 198, 0, 5277, -426.450, 124.736, -91.417, 'pack', ''),
('sunken_temple', 1, 198, 1, 8319, -423.830, 121.451, -91.401, 'pack', ''),
('sunken_temple', 1, 198, 2, 8319, -429.020, 128.809, -91.416, 'pack', ''),
('sunken_temple', 1, 200, 0, 5280, -427.249, 159.851, -90.869, 'pack', ''),
('sunken_temple', 1, 200, 1, 5283, -431.411, 163.683, -90.869, 'pack', ''),
('sunken_temple', 1, 200, 2, 5277, -436.859, 164.875, -90.866, 'pack', ''),
('sunken_temple', 1, 200, 3, 5277, -422.242, 156.176, -90.871, 'pack', '');
COMMIT;
