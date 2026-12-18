-- blackfathom_deeps: map 48, 7 legs, 381 steps, 145 pull groups, 201 unit rows, 8 way-back rows
--
-- bfd-full8-0401 (2026-12-11, level 26): step 276 (leg 4 seq 3, pull group 2) was fought on the pool edge, the party at
-- -724.8 -118.2, 1.7 yd (2D) over the wandering Deep Pool Threshfin 20027400 (-726.514 -118.253 -36.898, movetype 1), and the
-- step paused ("a fight lasted more than 180 s and no engaged unit lost hp in 60 s, kept on by entry 4827 at 97 %") because the
-- fish cannot be reached on the pool floor. Group 2 is now a stand pull from the dry point (-716.800 -90.933, 29.9 yd from that
-- spawn); pull group 1 keeps its own row one seq earlier.
--
-- bfd-full8-0401 step 342 (leg 5 seq 15, pull group 8): the tank and the healer died 14.9 yd (2D) from the wandering Twilight
-- Elementalist 20027423 (-833.015 -131.745, movetype 1, owned by the seq 17 pull) and 15.4 yd from group 9's 4813. Group 8 is
-- now a stand pull from the group 7 spot (-838.000 -108.300, 24 yd from that wanderer and 39 yd from the 4813 lane 800274280),
-- so the fight is held off the Kelris ring; pull groups 6 and 7 keep their rows one seq earlier.
--
-- Idempotent: every row keyed by (plan, leg, seq) with literal values, unit rows deleted and written again; never edit this
-- file once applied; add a newer migration.

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -721.240, `y` = -105.550, `z` = -30.080, `radius` = 7.0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '4809', `comment` = 'pull group 1', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 1;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -716.800, `y` = -90.933, `z` = -29.831, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'stand for pull group 2: the dry point, 29 yd from the wandering Threshfin 20027400 (bfd-full8-0401 step 276: the plain pull was fought on its pool edge)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 2;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -739.070, `y` = -106.350, `z` = -30.030, `radius` = 7.0, `item` = 0, `param` = 15, `flags` = 8192, `timeout_s` = 0, `entries` = '4811,4810', `comment` = 'pull group 2: stand pull from the dry point (seq 2), the fight held off the Threshfin pool edge (bfd-full8-0401 step 276)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 3;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -815.870, `y` = -103.770, `z` = -25.730, `radius` = 8.0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '4813,4814', `comment` = 'pull group 6', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 12;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -838.000, `y` = -108.300, `z` = -25.790, `radius` = 7.0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '4814', `comment` = 'pull group 7', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 13;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -838.000, `y` = -108.300, `z` = -25.790, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'stand for pull group 8: the group 7 spot, 24 yd from the wandering Elementalist 20027423 and 39 yd from the 4813 lane 800274280 (bfd-full8-0401 step 342: tank and healer died at the group 8 spot)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 14;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -846.980, `y` = -124.270, `z` = -25.790, `radius` = 7.0, `item` = 0, `param` = 25, `flags` = 8192, `timeout_s` = 0, `entries` = '4813', `comment` = 'pull group 8: stand pull from the group 7 spot (seq 14), tank and healer held off the Kelris ring (bfd-full8-0401 step 342)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 15;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 1;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 2;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 3;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 12;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 13;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 14;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 15;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 4, 1, 0, 4809, -721.244, -105.552, -30.078, 'pack', ''),
('blackfathom_deeps', 4, 3, 0, 4811, -736.063, -107.223, -30.059, 'pack', ''),
('blackfathom_deeps', 4, 3, 1, 4810, -742.068, -105.479, -30.007, 'pack', ''),
('blackfathom_deeps', 5, 12, 0, 4813, -813.087, -99.317, -25.670, 'pack', ''),
('blackfathom_deeps', 5, 12, 1, 4814, -818.654, -108.217, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 13, 0, 4814, -837.999, -108.302, -25.787, 'pack', ''),
('blackfathom_deeps', 5, 15, 0, 4813, -846.982, -124.266, -25.787, 'pack', '');
COMMIT;
