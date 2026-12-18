-- dire_maul_north: map 429, 5 legs, 172 steps, 69 pull groups, 240 unit rows
--
-- The live run dmn-r11b-0323 (2026-12-12, level 58) reached Captain Kromcrush's floor for the second time: step 152 (leg 3 seq
-- 11, pull group 5) ended its fight at t=2127 with the party at 65 %, step 153 (seq 12) reported the pack cleared at t=2137 and
-- step 154 (seq 13, the stand pull of groups 6+7 at 485.35 559.46) sent the stand pull out at t=2145, 18 s later, with no rest row
-- between; six seconds on, the tank was let go of the stand for Garog's attackers, the fight took 0 kills and everyone died to
-- Gordok Reaver 11450. Group 9 (leg 3 seq 18: Warlock 20134900 with the Reavers 20302375/20302376, also three elites) had no rest
-- before it either. The plan had rests before its two-elite pulls and none before these two three-elite ones.
--
-- The fix: a full rest row before each of the two three-elite stand pulls, both on walk points the leg already used, so the walk
-- into the rest is a move the plan already had:
--   * seq 12 (540.533 541.333 29.638, the seq 10 walk point) rests before groups 6+7: the nearest living unit there is group 8's
--     Reaver 20302371, 46.2 yd away, and no patrol lane is near; the walk on to the stand at 512.0 559.0 keeps 25.1 yd to the
--     nearest living unit;
--   * seq 18 (500.0 485.867 29.638, the old seq 16 walk point) rests before group 9: with group 8 dead the nearest living unit is
--     20302376, 59.9 yd away, and the Warlock 20134900's lane 801349000 is 68.5 yd; the walk on to the stand at 533.36 482.79
--     keeps 27.1 yd to it.
-- Two steps added, so leg 3 is renumbered from seq 12 (the old 12-16 become 13-17, the old 17-19 become 19-21) with their unit
-- rows; every value of the rows that stay is copied from the plan as it was, except the two pull comments that name their stand
-- seq and the old seq 17 walk row, which is now group 9's stand row.
--
-- Idempotent: leg 3 seq >= 12 is deleted and written again with literal values; never edit this file once applied; add a newer
-- migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` >= 12;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` >= 12;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 3, 12, 'rest', 0, 540.533, 541.333, 29.638, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before pull groups 6+7 (three elites), on the seq 10 walk point, 46.2 yd from the nearest living unit (dmn-r11b-0323: pulled 18 s after group 5 at 65 %)', 0),
('dire_maul_north', 3, 13, 'move', 0, 512.0, 559.0, 28.0, 0, 0, 0, 0, 0, '', 'pull stand for groups 6+7: 25.2/28.8 yd from the Reavers 20302374/20302373, 35.6 yd from the Warlock 20134902, 38.0 yd from group 8 (dmn-r10a-1817)', 0),
('dire_maul_north', 3, 14, 'pull', 0, 485.35, 559.46, 27.91, 11.5, 0, 30, 8192, 0, '11450,11448', 'pull groups 6+7 (two Reavers and the Warlock 10.4 yd off them: one fight); stand pull from seq 13 (dmn-r10a-1817)', 0),
('dire_maul_north', 3, 15, 'pull', 0, 491.5, 524.79, 27.92, 7.4, 0, 0, 0, 0, '11450', 'pull group 8', 0),
('dire_maul_north', 3, 16, 'move', 0, 495.467, 487.2, 30.438, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 3, 17, 'move', 0, 500.0, 485.867, 29.638, 0, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_north', 3, 18, 'rest', 0, 500.0, 485.867, 29.638, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before pull group 9 (three elites), on the seq 17 walk point, 59.9 yd from the nearest living unit (dmn-r11b-0323)', 0),
('dire_maul_north', 3, 19, 'move', 0, 533.36, 482.79, 29.82, 0, 0, 0, 0, 0, '', 'pull group 9 stand', 0),
('dire_maul_north', 3, 20, 'pull', 0, 563.23, 480.03, 29.49, 10.21, 0, 30, 8192, 0, '11448,11450', 'pull group 9; stand pull from seq 19 (533.36 482.79: 27.1/30.3 yd from its Reavers, 35.0 from the Warlock; dmn-r10a-1817)', 0),
('dire_maul_north', 3, 21, 'boss', 14325, 627.59, 481.721, 29.463, 0, 0, 0, 0, 0, '', 'boss', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 3, 14, 0, 11450, 483.424, 555.2, 27.912, 'pack', ''),
('dire_maul_north', 3, 14, 1, 11450, 487.285, 563.714, 27.912, 'pack', ''),
('dire_maul_north', 3, 14, 2, 11448, 476.998, 565.548, 27.998, 'pack', ''),
('dire_maul_north', 3, 15, 0, 11450, 497.733, 523.807, 27.998, 'pack', ''),
('dire_maul_north', 3, 15, 1, 11450, 484.101, 523.808, 27.998, 'pack', ''),
('dire_maul_north', 3, 20, 0, 11448, 568.204, 479.525, 29.547, 'pack', ''),
('dire_maul_north', 3, 20, 1, 11450, 563.17, 488.312, 29.463, 'pack', ''),
('dire_maul_north', 3, 20, 2, 11450, 558.31, 472.244, 29.464, 'pack', ''),
('dire_maul_north', 3, 21, 0, 14325, 627.59, 481.721, 29.463, 'boss', '');
COMMIT;
