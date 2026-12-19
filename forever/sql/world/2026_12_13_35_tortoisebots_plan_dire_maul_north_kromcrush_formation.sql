-- dire_maul_north: map 429, 5 legs, 186 steps, 73 pull groups, 235 unit rows
--
-- The live run dmn-krom1-2249 (2026-12-13, level 60, the r-krom split rows) died at global step 175 (leg 3 seq 20): the
-- 9a stand pull of the south Reaver 20302376 alone brought the Warlock 20134900, its Doomguard Minion 14385 and the north
-- Reaver 20302375 at once. world.creature_formations makes them one formation: leader 20302376 with members 20134900
-- (dist 30.258) and 20302375 (22.256), groupAI 3, so pulling any one of the three brings all three; the split's 10 yd
-- assist-call geometry missed it. The tank died to 20302376 at 68 %, then Krpri and Krrog to the Warlock, Krmag and Krhun
-- to the Doomguard: a wipe, 0 kills. The 9a row held only '11450', so the run's cc (the Warlock first) had no Warlock.
--
-- The fix: group 9 is one plain stand pull of the whole formation again, shaped like groups 6+7 (3,14): flags 8192 (no
-- fight-back bit: in krom1 the tank wait held the tank on the stand while the pack hit it), param 30, entries
-- '11448,11450' (the Warlock first, for the cc), shot from the seq 19 stand B 537.61 483.58 29.73: 23.6 / 26.0 / 30.9 yd
-- to the three units (the old seq 19 stand was 27.1 / 30.3 / 35.0: the Warlock out of the mage's 30 yd Polymorph). The
-- seq 18 full rest stays, 59.9 / 63.2 / 68.5 yd from them.
--
-- Idempotent: deletes leg 3 seq >= 19 (units first) and writes the same rows; never edit this file once applied; add a
-- newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` >= 19;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 3 AND `seq` >= 19;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 3, 19, 'move', 0, 537.61, 483.58, 29.73, 0, 0, 0, 0, 0, '', 'pull group 9 stand B: 23.6 / 26.0 / 30.9 yd to the Reaver 20302376, the Reaver 20302375 and the Warlock 20134900 (the Warlock inside the mage''s Polymorph)', 0),
('dire_maul_north', 3, 20, 'pull', 0, 563.23, 480.03, 29.49, 10.21, 0, 30, 8192, 0, '11448,11450', 'pull group 9: one creature formation (the Reaver 20302376 leads the Warlock 20134900 and the Reaver 20302375, groupAI 3: one pulled brings all three); stand pull from seq 19, after the seq 18 full rest (dmn-krom1-2249 step 175)', 0),
('dire_maul_north', 3, 21, 'boss', 14325, 627.59, 481.721, 29.463, 0, 0, 0, 0, 0, '', 'boss', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 3, 20, 0, 11448, 568.204, 479.525, 29.547, 'pack', ''),
('dire_maul_north', 3, 20, 1, 11450, 563.17, 488.312, 29.463, 'pack', ''),
('dire_maul_north', 3, 20, 2, 11450, 558.31, 472.244, 29.464, 'pack', ''),
('dire_maul_north', 3, 21, 0, 14325, 627.59, 481.721, 29.463, 'boss', '');
COMMIT;
