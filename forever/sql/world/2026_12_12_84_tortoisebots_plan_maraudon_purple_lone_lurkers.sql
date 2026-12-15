-- Maraudon (purple) leg 0 after live run marap-full8-2137 (2026-12-11, level 48, build 7c9698798): four pauses, all at
-- stand-pull rows (flag 8192) whose only unit is one Cavern Lurker 12223, verbatim "patrol pull: the pack's formation ... is
-- alive but did not come within sight of the stand in 600 s" (seq 158 once, seq 166 once, seq 180 twice).
-- The three spawns (20054662 617.374 -99.958 at seq 158, 20054655 699.160 -89.086 at seq 166, 20054641 765.097 -112.538 at
-- seq 180) are movetype 1 (random wander), path 0, each the only member of its formation, 0 yd from its row point: they are not
-- lane patrollers. Each row logged "stand pull: the pullback goes out" twice, 25 s apart, with no "stand-pull-open" and no fight;
-- the unit then counted as passed and StandPullAwayWait waited its 600 s and paused.
-- The same three rows, unchanged, opened within 2 s and killed their lurker in marap-full7-1758, and the plain pull at seq 171
-- (same build as full8) fought normally. These three rows become plain pulls; the rest and pull-stand rows before them (157,
-- 165, 179) stay, nothing else changes, and no unit row is touched.
-- Idempotent; never edit this file once applied; add a newer migration.
-- maraudon_purple: map 349, 6 legs, 1513 steps, 135 pull groups, 393 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 158;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 166;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 180;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('maraudon_purple', 0, 158, 'pull', 0, 617.370, -99.960, -57.420, 7.000, 0, 0, 0, 0, '12223', 'pull group 56 (lone Cavern Lurker 20054662, random wander, no path) as a plain pull (marap-full8-2137: its stand pull drew no fight and paused 600 s)'),
('maraudon_purple', 0, 166, 'pull', 0, 699.160, -89.090, -57.500, 5.000, 0, 0, 0, 0, '12223', 'pull group 40 (lone Cavern Lurker 20054655, random wander, no path) as a plain pull (marap-full8-2137: its stand pull drew no fight and paused 600 s)'),
('maraudon_purple', 0, 180, 'pull', 0, 765.097, -112.538, -57.417, 5.000, 0, 0, 0, 0, '12223', 'pull 12223 approach (lone Cavern Lurker 20054641, random wander, no path) as a plain pull (marap-full8-2137: its stand pull drew no fight and paused 600 s twice)');
COMMIT;
