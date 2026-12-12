-- blackfathom_deeps: map 48, 7 legs, 380 steps, 148 pull groups, 205 unit rows, 7 way-back rows
--
-- bfd-full-1500 (2026-12-09, level 26): after Lady Sarevess (step 100, leg 1 seq 9 at -305.6 409.4 -57.1) the next plan row was
-- leg 2 seq 0 at -353.3 137.1 -50.9, 276 yd away with no row in between. The run paused 'too-far' at -337.30 287.21 -52.57: the glue
-- found no leg within 120 yd (the way crosses the entrance pool) and the plan's own leg 0 entry walk runs the other way.
--
-- This migration inserts 7 move rows as leg 1 seq 10..16 after the boss row (no renumbering): rows 10 and 11 are the lead's track,
-- 12 the point the lead swam to, 13..16 the plan's own entry-walk rows of leg 0 (seq 31, 30, 29, 28) in reverse with their flags;
-- every hop from the boss to leg 2 seq 0 is under 100 yd. Idempotent: the inserted rows are deleted and written again. Never edit
-- this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 1 AND `seq` >= 10 AND `seq` <= 16;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('blackfathom_deeps', 1, 10, 'move', 0, -329.390, 342.130, -52.700, 0, 0, 0, 0, 0, '', 'way back from Lady Sarevess 1 (the lead''s track, bfd-full-1500)'),
('blackfathom_deeps', 1, 11, 'move', 0, -337.300, 287.210, -52.570, 0, 0, 0, 0, 0, '', 'way back from Lady Sarevess 2 (the lead''s track)'),
('blackfathom_deeps', 1, 12, 'move', 0, -324.740, 232.170, -55.780, 0, 0, 0, 524288, 0, '', 'way back across the entrance pool 1 (the lead swam here)'),
('blackfathom_deeps', 1, 13, 'move', 0, -320.000, 192.000, -55.780, 0, 0, 0, 524288, 0, '', 'way back across the entrance pool 2 (leg 0 seq 31, the entry walk)'),
('blackfathom_deeps', 1, 14, 'move', 0, -350.400, 194.930, -55.780, 0, 0, 0, 524288, 0, '', 'way back across the entrance pool 3 (leg 0 seq 30)'),
('blackfathom_deeps', 1, 15, 'move', 0, -370.400, 180.000, -55.780, 0, 0, 0, 524288, 0, '', 'way back across the entrance pool 4 (leg 0 seq 29)'),
('blackfathom_deeps', 1, 16, 'move', 0, -373.330, 165.330, -55.240, 0, 0, 0, 0, 0, '', 'way back to the Gelihast leg (leg 0 seq 28)');
COMMIT;
