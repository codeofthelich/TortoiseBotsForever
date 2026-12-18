-- blackfathom_deeps: map 48, 7 legs, 381 steps, 142 pull groups, 196 unit rows, 8 way-back rows
--
-- bfd-s13-1157 segment run (2026-12-13, level 26, AutoCc=0 StandPullPreCc=0 StallGuards=1, steps 269-380): the r12 rows loaded
-- (PLAN-CHECK 381 = 381) and steps 269-284 passed with 0 deaths. At step 286 = leg 4 seq 13 (the group 4 stand pull) the run
-- waited at the stand: "patrol pull: waiting at the stand for 4810 0x38 to come within 28.5 yd (now 60.3 / 50.9 / 37.4 / 27.7 yd,
-- out of sight)", "[patrol wait 164 s (2 x lap 65 s)]", then "pulling 4810" twice with no fight, 87 polls of "the pack's
-- formation 0x38 is alive out of sight: waiting at the stand for it to come round", then pause 1 "... did not come within sight
-- of the stand in 600 s". After a resume, pause 2 (the resume walk-back guard: "resume would walk into a live pack at -733.6
-- -65.0 -36.1 (step 281, held by entry 4812 guid 46 at 18.0 yd)"), then pause 1 again; the run stopped (0 deaths, 0 wipes,
-- 3 pauses).
--
-- Cause (spawn + path data): 20026332 does not patrol to the pool. Its path 800263320 is (-754.310 -58.169 -29.930) ->
-- (-817.287 -57.934 -29.684) -> (-816.993 -75.599 -29.739) -> back to the spawn: it walks WEST along the leg-5 corridor (y -58)
-- through leg 5's groups 0-3 and back to its spawn, the east end, every 65 s. The r12 stand is 22 yd north of that east end, but
-- the west ledge has no line of sight into the corridor: the run read the patroller "out of sight" even at 27.7 yd and its two
-- pull orders never landed. The plan already walks INTO the corridor at its east end: leg 5 (5,2) -726.933 -26.933 -29.831 ->
-- (5,3) -754.31 -58.17 -29.93 (= the patroller's spawn). A stand on that walk line looks straight down it at the east end.
--
-- Group 5 died at step 280 in the same segment (the walk to (4,7) -733.63 -64.98 passes 8.8 yd from it) but the plan still lists
-- it after group 4: a stand on the walk line is 23 yd from group 5 (dz 7.8), so group 5 is pulled FIRST.
--
-- So seq 12 becomes the plain pull of group 5 at the old seq 14 point with its two unit rows, seq 13 the stand S = the point
-- 20.0 yd from (5,3) on the (5,3) -> (5,2) line (-741.128 -43.129 -29.882, z interpolated on that line), seq 14 the stand pull
-- of group 4 (flag 8192) at the old seq 13 point with its unit row. Distances from S: 20.0 yd from the patroller's spawn; the
-- lane is within 28.5 yd from the east end to x -765.5 (11.1 yd); 26.4 / 29.4 yd from leg 5 group 0's 4810 / 4809; 23.2 / 23.4
-- yd from group 5 (pulled at seq 12); 40.5 yd from the pool 4812 20026324; 12.6 yd from the r12 stand. The nearest living packs
-- are the two group 16 ones 7.8 yd below the ledge (20026317 24.7 yd, 20026315 25.8 yd, 2D): plan_clearance's 8 yd height band
-- counts the lower floor, so the stand reports 24.7 yd to 20026317 and the seq 15 walk 6.5 / 8.5 yd to 20026315.
--
-- Idempotent: leg 4 seq 12-14 are deleted and written again in one transaction; never edit this file once applied; add a newer
-- migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 12;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 13;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 14;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 12;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 13;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 14;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('blackfathom_deeps', 4, 12, 'pull', 0, -723.690, -58.330, -37.650, 7.000, 0, 0, 0, 0, '4810', 'pull group 5 first: the group 4 stand on the corridor walk line is 23 yd from it (bfd-s13-1157)'),
('blackfathom_deeps', 4, 13, 'move', 0, -741.128, -43.129, -29.882, 0, 0, 0, 0, 0, '', 'stand for group 4 on the leg-5 corridor walk line, 20 yd from its patroller''s east turn: the west-ledge stand had no sight into the corridor (bfd-s13-1157 step 286)'),
('blackfathom_deeps', 4, 14, 'pull', 0, -754.310, -58.170, -29.930, 7.000, 0, 0, 8192, 0, '4810', 'pull group 4 (its 4810 walks the leg-5 corridor west and back every 65 s) from the corridor-mouth stand (stand pull; bfd-s13-1157)');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 4, 12, 0, 4810, -725.366, -60.119, -37.658, 'pack', ''),
('blackfathom_deeps', 4, 12, 1, 4810, -722.013, -56.544, -37.650, 'pack', ''),
('blackfathom_deeps', 4, 14, 0, 4810, -754.310, -58.169, -29.930, 'pack', '');
COMMIT;
