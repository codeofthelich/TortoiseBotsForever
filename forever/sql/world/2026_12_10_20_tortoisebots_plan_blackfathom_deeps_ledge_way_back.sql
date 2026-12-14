-- blackfathom_deeps: map 48, 7 legs, 381 steps, 148 pull groups, 205 unit rows, 8 way-back rows
--
-- bfd-full3-0018 (2026-12-10, level 26): the way back from Lady Sarevess paused six times at step 110: three members stood at
-- -328.8 282.4 -52.2 / -327.2 278.3 -50.3 / -331.3 281.6 -49.6, a ledge above the pool water (surface z -55.28), out of
-- combat, and the summon found no navmesh route into the pool; bfd-full2-1836 stuck at the same ledge. The old row 11
-- (-337.30 287.21 -52.57) stood on that ledge, so this migration puts rows 11 and 12 in the pool west of it: rows 11 and 12
-- are the lead's wet track of that run, 13..17 are the old 12..16 unchanged.
-- Idempotent: the inserted rows are deleted and written again. Never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 1 AND `seq` >= 10 AND `seq` <= 17;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('blackfathom_deeps', 1, 10, 'move', 0, -329.390, 342.130, -52.700, 0, 0, 0, 0, 0, '', 'way back from Lady Sarevess 1 (the lead''s track, bfd-full-1500)'),
('blackfathom_deeps', 1, 11, 'move', 0, -332.110, 298.960, -55.290, 0, 0, 0, 524288, 0, '', 'way back: in the pool north of the ledge (the lead''s track, bfd-full3-0018)'),
('blackfathom_deeps', 1, 12, 'move', 0, -350.400, 269.630, -55.280, 0, 0, 0, 524288, 0, '', 'way back: west of the ledge at -329 282 where three members stuck (bfd-full2-1836, bfd-full3-0018)'),
('blackfathom_deeps', 1, 13, 'move', 0, -324.740, 232.170, -55.780, 0, 0, 0, 524288, 0, '', 'way back across the entrance pool 1 (the lead swam here)'),
('blackfathom_deeps', 1, 14, 'move', 0, -320.000, 192.000, -55.780, 0, 0, 0, 524288, 0, '', 'way back across the entrance pool 2 (leg 0 seq 31, the entry walk)'),
('blackfathom_deeps', 1, 15, 'move', 0, -350.400, 194.930, -55.780, 0, 0, 0, 524288, 0, '', 'way back across the entrance pool 3 (leg 0 seq 30)'),
('blackfathom_deeps', 1, 16, 'move', 0, -370.400, 180.000, -55.780, 0, 0, 0, 524288, 0, '', 'way back across the entrance pool 4 (leg 0 seq 29)'),
('blackfathom_deeps', 1, 17, 'move', 0, -373.330, 165.330, -55.240, 0, 0, 0, 0, 0, '', 'way back to the Gelihast leg (leg 0 seq 28)');
COMMIT;
