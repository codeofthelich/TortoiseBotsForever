-- dire_maul_north: the stands of steps 11, 89, 119 and 132. Idempotent.
--
-- The live run dmn-full2-2202 (2026-12-09, level 58) stopped at step 132 with four wipes. Step 11 (leg 0 seq 11, the Mastiff
-- patrol 20189448 on the loop 801894480) never came into shot after 153 s: its stand 326.5 9.5 -13.1 is 12 yd above the loop
-- floor and the formation stayed out of sight of it; the resume's plain pull at the loop point 351.7 16.3 woke pull group 16's
-- Brute 11441 and Mage-Lords 11444 and wiped twice. Step 89 (leg 1 seq 22) walked into pull group 8's nine units from the move
-- row at 413.26 310.47; step 119 (leg 2 seq 3) was pulled from its Warlock's own spawn 379.625 466.833 and its summoned
-- Netherwalker 14389 plus the Reaver 11450 wiped the party; step 132 (leg 2 seq 16, the two Warlocks of group 9) wiped twice
-- with its Netherwalkers and then wiped three more times leaving the pack, until the run stopped before King Gordok.
--
-- The fix: pull group 10 is shot from 337.0 10.93 -19.4, on the loop's floor and 15.7 yd flat from its node 3 (25.6 and 28.1 yd
-- flat from pull group 16's Mage-Lords, so a resume does not join them, 41 yd from seq 49's Mastiffs). Pull group 8 and pull
-- group 0 are stand pulls from the move row right before them: leg 2 seq 2 moves back to the seq 1 point, 26.0 yd flat from the
-- Warlock and 22.7 from the Reaver (the party stays 22-29 yd off the pack: outside aggro, inside the shot). Pull group 9 gets its
-- stand by swapping two rows, so no step is added: seq 16 is the move at today's seq 17 point (27.9 and 27.5 yd flat from the two
-- Warlocks) and seq 17 is the pull that owns seq 16's two Warlocks. Every stand is 22 yd or more (3D) from every creature on its
-- floor that no earlier pull row owns, and each row sits on the stand's point: the run rests and pulls from where it stands.
--
-- dire_maul_north: map 429, 5 legs, 166 steps, 71 pull groups, 244 unit rows (unchanged: no step added or dropped).
--
-- Idempotent: keyed by (plan, leg, seq); the unit rows of seq 16 and 17 are deleted before the insert, so a second run writes the
-- same rows. Never edit this file once applied; add a newer migration.
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 337.000, `y` = 10.930, `z` = -19.400,
`comment` = 'pull stand (Mastiff loop, near its floor)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 10;
UPDATE `ai_dungeon_step` SET `param` = 30, `flags` = 8192,
`comment` = 'pull group 8; stand pull from seq 21'
WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 22;
UPDATE `ai_dungeon_step` SET `x` = 381.220, `y` = 440.898, `z` = -5.141,
`comment` = 'pull group 0 stand'
WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` = 2;
UPDATE `ai_dungeon_step` SET `param` = 30, `flags` = 8192,
`comment` = 'pull group 0; stand pull from seq 2'
WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` = 3;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = 508.267, `y` = 594.933, `z` = -25.295, `radius` = 0,
`entries` = '', `param` = 0, `flags` = 0,
`comment` = 'pull group 9 stand'
WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` = 16;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = 482.400, `y` = 603.940, `z` = -25.320, `radius` = 5.140,
`entries` = '11448', `param` = 30, `flags` = 8192,
`comment` = 'pull group 9; stand pull from seq 16'
WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` = 17;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` = 16;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` = 17;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 2, 17, 0, 11448, 480.812, 600.120, -25.320, 'pack', ''),
('dire_maul_north', 2, 17, 1, 11448, 483.991, 607.756, -25.321, 'pack', '');
COMMIT;
