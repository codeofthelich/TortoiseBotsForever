-- The Hall of Thanes (hall_of_thanes) leg 0 (faldrim_anvilmar), seq 15-23: the full run hall-full1-2115 stopped at global step 17
-- (pull group 16): the mage, the hunter and the healer stood at 39.9 45.8 489.4, off the navmesh, in the pit between the west ramp
-- (x 22-31) and the east ramp (x 79-85) below the north edge of the z 500 hall, 34 yd from the tank; "no navmesh route reaches it"
-- refused every summon and walk. They were held on the z 500 hall while the tank pulled the north room (z 489.6) below; the fight
-- tether then walked them toward the tank in a straight line at the tank's height (43.1 42.4 489.4, 44.0 41.9 489.4, 39.9 45.8 489.4:
-- off the mesh) and they dropped 10.6 yd off the edge. Now the party gathers at the head of the west ramp (M_A), walks down it and
-- gathers on the north-room floor (M_B) before pull group 14, so pull groups 14-17 are fought with the whole party on one floor.
--
-- Idempotent: deletes leg 0 seq 15-23 (units first) and writes the same rows; never edit this file once applied; add a newer migration.
--
-- hall_of_thanes: map 3065, 5 legs, 78 steps, 59 pull groups, 117 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'hall_of_thanes' AND `leg` = 0 AND `seq` BETWEEN 15 AND 23;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'hall_of_thanes' AND `leg` = 0 AND `seq` BETWEEN 15 AND 23;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('hall_of_thanes', 0, 15, 'move', 0, 26.500, 33.000, 500.200, 0.000, 0, 0, 0, 0, '', 'M_A: the head of the west ramp, 5.5+ yd west of the pit below the hall''s north edge (x 32-78); the party gathers here, not over the pit (hall-r3, hall-full1-2115)'),
('hall_of_thanes', 0, 16, 'move', 0, 22.000, 64.000, 489.500, 0.000, 0, 0, 0, 0, '', 'M_B: the north-room floor at the foot of the west ramp; pull groups 14-17 are fought with the party on this floor (hall-r3, hall-full1-2115)'),
('hall_of_thanes', 0, 17, 'pull', 0, 26.000, 70.120, 489.590, 10.000, 0, 0, 0, 0, '263389', 'pull group 14'),
('hall_of_thanes', 0, 18, 'pull', 0, 47.670, 74.200, 489.590, 19.500, 0, 0, 0, 0, '263390,263389', 'pull group 15'),
('hall_of_thanes', 0, 19, 'pull', 0, 84.620, 72.560, 489.590, 14.000, 0, 0, 0, 0, '263389,263390', 'pull group 16'),
('hall_of_thanes', 0, 20, 'pull', 0, -12.350, 67.350, 489.480, 13.700, 0, 0, 0, 0, '263389,263390', 'pull group 17'),
('hall_of_thanes', 0, 21, 'boss', 261306, 61.084, 8.154, 501.594, 0.000, 0, 0, 0, 120, '', 'boss'),
('hall_of_thanes', 0, 22, 'wait_object', 642024, 26.495, -58.706, 488.971, 0.000, 0, 1, 0, 120, '', 'wait for object 642024 active: Faldrim Anvilmar''s death opens the Portcullis 642024 out of Anvilmar''s Rest (classic_instance_hall_of_thanes: DoorData OpenWhenDone); a shut door keeps the way to Magmatus closed.'),
('hall_of_thanes', 0, 23, 'wait_object', 642025, 81.745, -58.723, 488.971, 0.000, 0, 1, 0, 120, '', 'wait for object 642025 active: Faldrim Anvilmar''s death opens the Portcullis 642025 out of Anvilmar''s Rest (classic_instance_hall_of_thanes: DoorData OpenWhenDone); the second of the two doors into the southern hall.');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('hall_of_thanes', 0, 17, 0, 263389, 26.004, 70.115, 489.594, 'pack', ''),
('hall_of_thanes', 0, 18, 0, 263390, 38.227, 73.938, 489.594, 'pack', ''),
('hall_of_thanes', 0, 18, 1, 263390, 47.747, 74.807, 489.594, 'pack', ''),
('hall_of_thanes', 0, 18, 2, 263389, 57.033, 73.863, 489.594, 'pack', ''),
('hall_of_thanes', 0, 19, 0, 263389, 81.689, 69.889, 489.594, 'pack', ''),
('hall_of_thanes', 0, 19, 1, 263390, 87.557, 75.229, 489.594, 'pack', ''),
('hall_of_thanes', 0, 20, 0, 263389, -10.418, 70.487, 489.481, 'pack', ''),
('hall_of_thanes', 0, 20, 1, 263390, -14.290, 64.212, 489.478, 'pack', ''),
('hall_of_thanes', 0, 21, 0, 261306, 61.084, 8.154, 501.594, 'boss', '');
COMMIT;
