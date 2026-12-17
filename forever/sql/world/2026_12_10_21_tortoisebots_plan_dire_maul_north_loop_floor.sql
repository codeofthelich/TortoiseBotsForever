-- dire_maul_north: the Mastiff loop's stands stay on its floor, pull group 16 before the loop. Idempotent.
--
-- The live run dmn-full3-0055 (2026-12-10, level 58) stopped at step 13 with four wipes and 22 deaths at the Mastiff loop.
-- Step 11 (leg 0 seq 11) pulled the Mastiff patrol 20189448 from its loop point 351.73 16.32, only 12.4 and 12.6 yd from pull
-- group 16's Mage-Lords (356.308 27.844 and 364.345 17.363), so every fight there woke that pack, King Gordok's Brute and
-- Mage-Lord included. Steps 12/13 (rest and move) still stood on the old ledge stand 326.5 9.5 -13.1, 6 yd above the loop
-- floor, and the walk back up from the floor had no way: three "stall:no-motion" pauses of 32 s.
--
-- The fix: seq 12/13 sit on the seq 10 point 337.0 10.93 -19.4, the loop's floor, and the two pulls swap, so pull group 16 is
-- killed from that stand first (its nearest unit, the Mage-Lord 356.308 27.844, is 26.3 yd away, 3D: outside the aggro ring,
-- inside a ranged shot) and the Mastiff patrol is pulled from the same stand afterwards (seq 17, 16.7 yd away). No step is added
-- or dropped.
--
-- dire_maul_north: map 429, 5 legs, 166 steps, 71 pull groups, 244 unit rows (unchanged: no step added or dropped).
--
-- Idempotent: keyed by (plan, leg, seq); the unit rows of seq 11 and 17 are deleted before the insert. Never edit this file once
-- applied; add a newer migration.
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 337.000, `y` = 10.930, `z` = -19.400
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 12;
UPDATE `ai_dungeon_step` SET `x` = 337.000, `y` = 10.930, `z` = -19.400
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 13;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = 365.800, `y` = 27.110, `z` = -25.250, `radius` = 10.860,
`entries` = '11441,11444', `param` = 0, `flags` = 8192, `item` = 0, `timeout_s` = 0,
`comment` = 'pull group 16; stand pull from seq 10 (before the Mastiff loop, dmn-full3-0055)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = 351.730, `y` = 16.324, `z` = -25.235, `radius` = 5.000,
`entries` = '13036', `param` = 0, `flags` = 8192, `item` = 0, `timeout_s` = 0,
`comment` = 'pull group 10 (Mastiff patrol); stand pull on its loop, after group 16'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 17;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 11;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 17;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 0, 11, 0, 11441, 367.083, 36.711, -24.712, 'pack', ''),
('dire_maul_north', 0, 11, 1, 11441, 375.465, 26.511, -25.888, 'pack', ''),
('dire_maul_north', 0, 11, 2, 11444, 356.308, 27.844, -24.904, 'pack', ''),
('dire_maul_north', 0, 11, 3, 11444, 364.345, 17.363, -25.504, 'pack', ''),
('dire_maul_north', 0, 17, 0, 13036, 371.896, -38.105, -24.884, 'pack', ''),
('dire_maul_north', 0, 17, 1, 13036, 371.063, -40.397, -24.986, 'pack', ''),
('dire_maul_north', 0, 17, 2, 13036, 374.062, -39.045, -24.816, 'pack', ''),
('dire_maul_north', 0, 17, 3, 13036, 366.174, -33.363, -24.998, 'patrol', '');
COMMIT;
