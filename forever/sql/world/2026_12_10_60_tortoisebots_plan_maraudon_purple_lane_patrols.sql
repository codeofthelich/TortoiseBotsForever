-- Maraudon (purple) leg 0, the two patrol lanes whose ground the walks and pulls of steps 384-541 cross (issue #1043): lane
-- 800546930 (Deeprot Tangler 13142, spawn 20054693 at 617.453 -354.993) passes 5.4 yd from step 384's units and 0.0-9.9 yd from
-- the walks and pulls at 385-386, 414-416, 425-429, 507-511 and 539-541, and lane 800547330 (11792, spawn 20054733 at
-- 607.021 -380.379) passes 2.4-6.7 yd from step 415's units and the same walks; both patrollers were pulled only at steps 550 and
-- 549, at the end of the leg. Their unit rows move to the first pull whose ground each lane crosses: the 13142 joins group 48
-- (384) and the 11792 joins group 57 (415), so steps 549 and 550 no longer pull them; 549 becomes a move over its own point and
-- group 68 keeps only its 13141. Idempotent; never edit this file once applied; add a newer migration.
-- maraudon_purple: map 349, 6 legs, 1513 steps, 138 pull groups, 395 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 384 AND `idx` = 2;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 415 AND `idx` = 5;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 549;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 550;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 415;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 549;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 550;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('maraudon_purple', 0, 415, 'pull', 0, 637.870, -313.860, -51.570, 5.000, 0, 0, 0, 0, '12217,12216,11791,11792', 'pull group 57'),
('maraudon_purple', 0, 549, 'move', 0, 607.020, -380.380, -52.020, 0.000, 0, 0, 0, 0, '', 'approach path (its pull moved to step 415)'),
('maraudon_purple', 0, 550, 'pull', 0, 619.170, -352.110, -51.980, 5.000, 0, 0, 0, 0, '13141', 'pull group 68');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('maraudon_purple', 0, 384, 2, 13142, 617.453, -354.993, -52.019, 'patrol', 'lane 800546930'),
('maraudon_purple', 0, 415, 5, 11792, 607.021, -380.379, -52.019, 'patrol', 'lane 800547330'),
('maraudon_purple', 0, 550, 0, 13141, 620.877, -349.230, -51.936, 'pack', '');
COMMIT;
