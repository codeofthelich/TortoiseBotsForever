-- dire_maul_north: map 429, 5 legs, 190 steps, 74 pull groups, 239 unit rows
--
-- dmn-r8a-1708 (2026-12-15, forever-test6, level 58, live/dmn-r3 4269c668e + live edits dmn-r3..dmn-r8) ran 71-84 clean (0
-- deaths) and paused at global 85 = (1,18), the stand pull of Guard Fengus 14321 (lane 800843790) from the stand F 480.0 322.0
-- (1,17): in 600 s his closest readings were 28.8, 29.4, 30.2, 30.8 yd, never within the 28.5 yd shot (ranged 29.5 - 1.0
-- margin), so the pull never fired. 28.8 yd from F on his east leg is x 457.96 y 340.54: his lap turned there, short of the
-- turn node 470.633 340.428.
-- The stand moves 3.16 yd toward that point, to F' 479.0 325.0 2.97 (same floor):
--   * F' to the observed closest point 26.16 yd (2.34 yd inside the shot), to the turn node 17.55 yd (was 28.80 / 20.67);
--   * F' to group 6 (flat): Mastiff 20302386 39.4, Brute 20134791 42.6, Mastiff 20302385 44.7, Mastiff 20302384 52.7 yd (was
--     41.7 / 45.2 / 47.7 / 55.4): far outside their aggro and the 10 yd family assist;
--   * F' to the next static spawns not yet dead: Brute 20134797 35.3 yd (ledge, z 11.2), Mastiff 20198299 36.8 yd;
--   * on his east leg he comes within 28.5 yd of F' at x 455.1 (was 458.3), 11.1 yd from Mastiff 20302386's spawn (was 14.2).
-- Only (1,17) changes (point and comment); (1,18) keeps its point, radius, param 30 and flags. Counts and global numbers stay.
--
-- Idempotent: deletes leg 1 seq 17 (no unit rows) and writes it again; never edit this file once applied; add a newer
-- migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 17;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 17;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 17, 'move', 0, 479.0, 325.0, 2.97, 0, 0, 0, 0, 0, '', 'stand F'' for Guard Fengus: 26.2 yd from the x 458.0 turn of his short lap (dmn-r8a: 28.8 yd from 480.0 322.0), 17.6 yd from his lane''s east turn 470.6 340.4, 39.4+ yd from group 6', 0);
COMMIT;
