-- uldaman: map 70, 14 legs, 140 steps, 63 pull groups, 209 unit rows
--
-- uldaman (map 70), live run uld-full3-0135 (2026-12-10, level 44, two wipes). Step 82 was the stand pull of the two
-- Sharpshooters 7290: the stand at -4.4 365.0 -42.8 saw both of them (20.4 / 24.7 yd) and they shot from their spawns while Ulrog
-- 7291 ran at the party, so the fight drifted into group 5 (4848/4849) and Galgann's Geologist 7030 and five died. The stand now
-- stands at -9.0 356.0 -41.1, around the wall corner: 30.2 / 34.0 yd flat from the two Sharpshooters, whose only walk to it crosses
-- the unwalkable stretch at -8..-5 359-369, and 30+ yd from every other living unit. Step 130's pull of group 2 at 125.9 224.2 held
-- the lane 800283650 Stone Steward: its loop ends inside the pack at 130.9 226.1, so it joined the fight whenever it was near that
-- end (seven deaths). It is now pulled alone at its lane node 172.9 246.0, before group 2, which keeps its own Steward and the lane
-- 800335120 one; group 2's unit row at the lane Steward's spawn 154.882 284.294 -26.582 is gone.
-- Idempotent: one transaction updates the leg 7 stand and rewrites leg 12 seq 4-7 (the step and unit rows from seq 4 on are deleted first, so a
-- second run writes the same rows). Never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'uldaman' AND `leg` = 12 AND `seq` >= 4 AND `seq` <= 7;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'uldaman' AND `leg` = 12 AND `seq` >= 4 AND `seq` <= 7;
UPDATE `ai_dungeon_step` SET `x` = -9.000, `y` = 356.000, `z` = -41.100, `comment` = 'pull group 4 stand (out of the Sharpshooters'' sight)'
    WHERE `plan` = 'uldaman' AND `leg` = 7 AND `seq` = 7 AND `kind` = 'move';
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('uldaman', 12, 4, 'pull', 0, 172.900, 246.000, -29.400, 10.000, 0, 0, 0, 0, '4860', 'pull the lane 800283650 Stone Steward alone at its lane node, before group 2'),
('uldaman', 12, 5, 'pull', 0, 125.920, 224.180, -42.400, 18.600, 0, 0, 0, 0, '7397,7396,4860', 'pull group 2'),
('uldaman', 12, 6, 'move', 0, 79.400, 216.800, -54.900, 0, 0, 0, 0, 0, '', 'pull group 4 approach'),
('uldaman', 12, 7, 'pull', 0, 58.660, 250.660, -52.190, 24.100, 0, 0, 0, 0, '4860,7397,7396', 'pull group 4');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('uldaman', 12, 4, 0, 4860, 154.882, 284.294, -26.582, 'patrol', ''),
('uldaman', 12, 5, 0, 4860, 127.470, 224.281, -42.407, 'pack', ''),
('uldaman', 12, 5, 1, 4860, 64.324, 239.000, -52.198, 'patrol', ''),
('uldaman', 12, 5, 2, 7396, 122.578, 224.795, -42.406, 'pack', ''),
('uldaman', 12, 5, 3, 7396, 123.441, 220.494, -42.408, 'pack', ''),
('uldaman', 12, 5, 4, 7396, 132.370, 225.131, -42.407, 'pack', ''),
('uldaman', 12, 5, 5, 7397, 131.392, 230.027, -42.405, 'pack', ''),
('uldaman', 12, 5, 6, 7396, 118.210, 220.368, -42.405, 'pack', ''),
('uldaman', 12, 7, 0, 7396, 59.653, 247.481, -52.198, 'pack', ''),
('uldaman', 12, 7, 1, 7397, 58.399, 254.443, -52.198, 'pack', ''),
('uldaman', 12, 7, 2, 7397, 61.976, 247.810, -52.198, 'pack', ''),
('uldaman', 12, 7, 3, 7396, 55.033, 254.895, -52.198, 'pack', ''),
('uldaman', 12, 7, 4, 7396, 65.102, 251.421, -52.198, 'pack', ''),
('uldaman', 12, 7, 5, 4860, 61.616, 238.023, -52.198, 'pack', ''),
('uldaman', 12, 7, 6, 7396, 48.824, 260.620, -52.115, 'pack', '');
COMMIT;
