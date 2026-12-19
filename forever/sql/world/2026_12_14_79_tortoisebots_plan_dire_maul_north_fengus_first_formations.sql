-- dire_maul_north: map 429, 5 legs, 187 steps, 73 pull groups, 238 unit rows
--
-- The live run dmn-full2-1009 (level 60, live/dmn-kromboss, AutoCc=0 StandPullPreCc=0 StallGuards=1, from step 0) stopped at
-- global 98 of 186. Three plan causes, read against the world DB's creature_formations and the lanes of paths-map429.tsv:
-- 1. global 81 (pull group 6): Guard Fengus 14321 joined (the tank picked him up off the healer) and the tank died. His lane
--    800843790 runs the north corridor y 340-343 from x 296 to its east turn 470.6 340.4, through groups 5, 6 and 7, and the
--    plan pulled all three before his stand pull. He is now pulled first, from stand F 480.0 322.0 2.97 (20.7 yd from his east
--    turn, 41.7+ yd from group 6) right after group 5; his old stand S1 row and pull row go, so later seq numbers stay.
-- 2. global 94: the Brute 20134821 leads a creature formation with the Mage-Lords 20134841 and 20134842 (the old group 14),
--    so the stand pull brought three elites; the row listed the Brute only. Two Mage-Lord guids killed the mage and the tank,
--    two Brutes the healer and the hunter: full wipe. The Mage-Lords are now the row's own units (the row holds until they die).
-- 3. global 98: the Brute 20201615 never came into shot: held by the other edge Brute 20201617 (the same rectangle walked the
--    other way, always near the pull's way), then out of sight of T 393.333 320.0 9.905 at 28.8-30.3 yd for 179 s, three
--    pauses. Both Brutes are now one stand pull from the ramp top R 393.6 315.467 11.238 (ledge level, 19.2 / 18.6 yd from
--    their lanes); the fight still goes back to S2b. Row seq 35 stays (its Brute is then dead: it clears).
--
-- Idempotent: deletes leg 1 seq 14-17, 27, 30 and 31 (units first) and writes the same rows; never edit this file once applied;
-- add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` BETWEEN 14 AND 17;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` BETWEEN 14 AND 17;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 27;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 27;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 30;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 30;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 31;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 31;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 14, 'move', 0, 480.0, 322.0, 2.97, 0, 0, 0, 0, 0, '', 'stand F for Guard Fengus: 20.7 yd from the east turn 470.6 340.4 of his lane 800843790, 41.7+ yd from group 6 (dmn-full2-1009)', 0),
('dire_maul_north', 1, 15, 'pull', 0, 470.633, 340.428, 2.852, 5, 0, 30, 16785408, 0, '14321', 'Guard Fengus before groups 6 and 7: his lane 800843790 runs through both; stand pull from seq 14 at his east turn (dmn-full2-1009)', 0),
('dire_maul_north', 1, 16, 'pull', 0, 444.62, 353.23, 3.38, 13.21, 0, 0, 0, 0, '11441,13036', 'pull group 6', 0),
('dire_maul_north', 1, 17, 'pull', 0, 405.93, 333.93, 2.87, 8.86, 0, 0, 0, 0, '11441,13036', 'pull group 7', 0),
('dire_maul_north', 1, 27, 'pull', 0, 393.205, 298.152, 11.209, 5, 0, 30, 83894272, 0, '11441,11444', 'ledge-edge Brute 20134821 (lane 801348210) and the two Mage-Lords 20134841/20134842 of its creature formation; stand pull from seq 26 (dmn-full2-1009)', 0),
('dire_maul_north', 1, 30, 'move', 0, 393.6, 315.467, 11.238, 0, 0, 0, 0, 0, '', 'ramp top stand R for the edge Brutes 20201615/20201617: ledge level, sight of the y 296 edge, 19.2/18.6 yd from their lanes (dmn-full2-1009)', 0),
('dire_maul_north', 1, 31, 'pull', 0, 393.103, 296.272, 11.203, 5, 0, 30, 83894272, 0, '11441', 'the two edge Brutes 20201615 (lane 802016150) and 20201617 (lane 802016170), one rectangle walked both ways: one stand pull from seq 30, fight back at S2b (dmn-full2-1009)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 15, 0, 14321, 385.594, 316.105, 11.221, 'pack', ''),
('dire_maul_north', 1, 16, 0, 11441, 445.038, 350.688, 2.936, 'pack', ''),
('dire_maul_north', 1, 16, 1, 13036, 438.79, 359.04, 3.86, 'pack', ''),
('dire_maul_north', 1, 16, 2, 13036, 450.12, 359.17, 3.86, 'pack', ''),
('dire_maul_north', 1, 16, 3, 13036, 444.55, 344.04, 2.85, 'pack', ''),
('dire_maul_north', 1, 17, 0, 11441, 402.45, 333.237, 2.931, 'pack', ''),
('dire_maul_north', 1, 17, 1, 13036, 406.439, 338.762, 2.852, 'pack', ''),
('dire_maul_north', 1, 17, 2, 13036, 406.226, 329.314, 2.85, 'pack', ''),
('dire_maul_north', 1, 17, 3, 13036, 408.598, 334.396, 2.85, 'pack', ''),
('dire_maul_north', 1, 27, 0, 11441, 420.708, 212.934, 11.215, 'pack', ''),
('dire_maul_north', 1, 27, 1, 11444, 413.308, 200.467, 11.298, 'pack', ''),
('dire_maul_north', 1, 27, 2, 11444, 425.703, 203.455, 11.29, 'pack', ''),
('dire_maul_north', 1, 31, 0, 11441, 332.414, 296.704, 11.204, 'pack', ''),
('dire_maul_north', 1, 31, 1, 11441, 436.962, 297.392, 11.203, 'pack', '');
COMMIT;
