-- uldaman: map 70, 14 legs, 139 steps, 62 pull groups, 209 unit rows
--
-- uldaman (map 70), leg 9 the Keeper's door (live run uld-full2-2203, 2026-12-09: step 113, the plain pull of group 4
-- from 13.0 243.3 -33.6 with radius 22.9, drew all five units spread over y 224-245; nine deaths at 10-21 222-257, a wipe and the
-- back-off pause at the pull point). Three more Stonevault elites stood among the south units with no row owning them: 7320 spawns
-- 20027515 at 28.386 220.067 and 20027516 at 25.083 214.221, and 7321 spawn 20027518 at 19.955 215.548. The pack is now two stand pulls off the plan's own walk: the
-- move at seq 9 stands at 13.125 268.0 (23-26 yd from the three north units) and pulls them at seq 10; the new move at seq 11
-- stands at 13.0 247.5 (24-35 yd from the five south units, the three unlisted elites included) and pulls them at seq 12. The old
-- stand and door rows follow, unchanged, as seq 13 and 14.
-- Idempotent: one transaction deletes leg 9's step and unit rows from seq 10 to 14 and writes them again, and the stand move is a
-- fixed UPDATE. Never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'uldaman' AND `leg` = 9 AND `seq` >= 10 AND `seq` <= 14;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'uldaman' AND `leg` = 9 AND `seq` >= 10 AND `seq` <= 14;
UPDATE `ai_dungeon_step` SET `x` = 13.125, `y` = 268.000, `z` = -35.784, `comment` = 'pull group 4a stand'
    WHERE `plan` = 'uldaman' AND `leg` = 9 AND `seq` = 9 AND `kind` = 'move';
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('uldaman', 9, 10, 'pull', 0, 13.016, 243.259, -33.595, 7.000, 0, 30, 8192, 0, '7320,7321', 'pull group 4a (north three); stand pull from seq 9'),
('uldaman', 9, 11, 'move', 0, 13.000, 247.500, -34.400, 0, 0, 0, 0, 0, '', 'pull group 4b stand'),
('uldaman', 9, 12, 'pull', 0, 21.305, 221.531, -31.372, 13.000, 0, 30, 8192, 0, '7320,7321', 'pull group 4b (south five, three of them unlisted before); stand pull from seq 11'),
('uldaman', 9, 13, 'move', 0, 46.500, 247.200, -26.500, 0, 0, 0, 0, 0, '', 'stand'),
('uldaman', 9, 14, 'open', 124368, 50.000, 247.200, -26.500, 0, 0, 0, 0, 0, '', 'open');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('uldaman', 9, 10, 0, 7321, 16.013, 241.900, -32.902, 'pack', ''),
('uldaman', 9, 10, 1, 7320, 16.340, 245.154, -33.768, 'pack', ''),
('uldaman', 9, 10, 2, 7321, 6.695, 242.724, -34.116, 'pack', ''),
('uldaman', 9, 12, 0, 7320, 9.201, 224.056, -31.864, 'pack', ''),
('uldaman', 9, 12, 1, 7321, 27.678, 226.454, -31.787, 'pack', ''),
('uldaman', 9, 12, 2, 7320, 28.386, 220.067, -31.442, 'pack', ''),
('uldaman', 9, 12, 3, 7321, 19.955, 215.548, -30.396, 'pack', ''),
('uldaman', 9, 12, 4, 7320, 25.083, 214.221, -30.539, 'pack', '');
COMMIT;
