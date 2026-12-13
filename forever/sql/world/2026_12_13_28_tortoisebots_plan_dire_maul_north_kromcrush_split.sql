-- dire_maul_north: map 429, 5 legs, 189 steps, 74 pull groups, 235 unit rows
--
-- The live run dmn-fb60-2001 (2026-12-13, level 60) died at global step 175 (leg 3 seq 20): the party stood on the seq 19
-- stand (533.36 482.79) 24 s after group 8's last loot and fought all three elites there. In 42 s Gawar (tank) died to a
-- Reaver at 543.1 483.3, 11 yd east of the stand, then Gapri at 532.7 485.2, Gamag at 532.0 485.2, Gahun at 544.2 482.7 and
-- Garog to the Warlock at 535.3 482.9; the last Reaver evaded home at 69 % hp and the run paused: "regroup: Gahun lies 17.5
-- yd from a live pack (11450) at 558.3 472.2 29.5". One help later the pack and Kromcrush died: 186/186 steps, 10 deaths.
-- A plain pull of the pack had done the same (dmn-r10a-1817: 7 deaths, the back-off pause); one three-elite fight at the
-- stand is still beyond the party.
--
-- From the seq 19 stand the south Reaver 20302376 is 27.1 yd, the north Reaver 20302375 30.3 and the Warlock 20134900 35.0;
-- between them 20302376 is 12.3 yd from the Warlock and 16.8 from the north Reaver, the last two 10.1 apart, so the core's
-- 10 yd assist call brings 20302376 alone, while a warrior's 30 yd shot cannot reach 20302375 from seq 19.
-- The fix: two stand pulls fought back at the full rest (500.0 485.867 29.638, 59.9/63.2/68.5 yd from the three units):
-- 9a (seq 20) shoots 20302376 from the seq 19 stand; 9b (seq 23) the Warlock and the north Reaver from the new stand
-- 537.61 483.58 (probed: 26.0 yd from 20302375, 30.9 from the Warlock, both hops to the rest complete). Three rows are
-- added; unit rows are re-homed, none added or removed.
--
-- Idempotent: leg 3 unit rows from seq 20 and step rows from seq 20 are deleted and written again with literal values;
-- never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` >= 20;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` >= 20;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 3, 20, 'pull', 0, 558.31, 472.244, 29.464, 5.0, 0, 30, 67117056, 0, '11450', 'pull group 9a: the south Reaver 20302376 alone (12.3 yd from the Warlock, 16.8 from the north Reaver); shot from seq 19 (27.1 yd), fought back at the seq 18 rest (dmn-fb60-2001 step 175)', 0),
('dire_maul_north', 3, 21, 'rest', 0, 500.0, 485.867, 29.638, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before pull group 9b, the seq 18 rest point: 63.2 yd from the Reaver 20302375, 68.5 from the Warlock 20134900; 9b''s fight point', 0),
('dire_maul_north', 3, 22, 'move', 0, 537.61, 483.58, 29.73, 0, 0, 0, 0, 0, '', 'pull group 9b stand: 26.0 yd from the Reaver 20302375, 30.9 from the Warlock 20134900 (the seq 19 stand is 30.3 yd: out of the 30 yd shot)', 0),
('dire_maul_north', 3, 23, 'pull', 0, 565.687, 483.918, 29.505, 5.1, 0, 30, 67117056, 0, '11448,11450', 'pull group 9b: the Warlock 20134900 and the north Reaver 20302375 (10.1 yd apart: one fight of two); shot from seq 22, fought back at the seq 21 rest (dmn-fb60-2001 step 175)', 0),
('dire_maul_north', 3, 24, 'boss', 14325, 627.59, 481.721, 29.463, 0, 0, 0, 0, 0, '', 'boss', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 3, 20, 0, 11450, 558.31, 472.244, 29.464, 'pack', ''),
('dire_maul_north', 3, 23, 0, 11448, 568.204, 479.525, 29.547, 'pack', ''),
('dire_maul_north', 3, 23, 1, 11450, 563.17, 488.312, 29.463, 'pack', ''),
('dire_maul_north', 3, 24, 0, 14325, 627.59, 481.721, 29.463, 'boss', '');
COMMIT;
