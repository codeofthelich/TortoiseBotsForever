-- blackfathom_deeps: map 48, 7 legs, 381 steps, 142 pull groups, 196 unit rows, 8 way-back rows
--
-- bfd-s11b-0551 (2026-12-13, level 26, from step 186): leg 4 starts at step 273. Steps 273-286 walked clean, and step 285
-- (leg 4 seq 12, pull group 4) also cleared group 5 (seq 13). The run then paused at step 287 = leg 4 seq 14, "pull group 6":
-- its two Twilight Loreseekers 4812 stand on the pool floor (20026324 -722.41 -79.03 -37.66 and 20027398 -720.51 -80.98
-- -37.75) and the fight spread over the pool (members at -699 -74 .. -703 -85, floor z -37.7). It engaged two Deep Pool
-- Threshfins 4827 ("waiting for this step's pack: 4827 100 %, 4827 100 %", re-pull 1 of 3): the warrior swam after one to
-- -727.6 -117.4 at the surface (z -30.5), 1.4 yd (2D) above the spawn 20027400 (-726.51 -118.25 -36.90); the other is the
-- wanderer 20026314 (-700.74 -77.36 -38.34), 20.1 yd from group 6's units. Threshfins stay 6+ yd under a party at the surface,
-- so nobody can hit them and "a fight lasted more than 180 s ... kept on by entry 4827 attackable at 86 %".
--
-- Pauses 2 and 3: after the resume the run walked back along the leg 4 route and the #1013 resume gate (the step numbers it
-- reads are idx+1) read the replay point of seq 10 (-724.533 -6.667 -29.831) "held by entry 4810 guid 62 at 24.8 yd in the
-- pack of step 306" = seq 32, group 15 (4810 20026320 -744.607 7.865, exactly 24.8 yd). Group 14 (seq 31: 4810 20026321 and
-- 4812 20026322 at -723.08 4.66 / -719.86 4.31) stands 11.5-11.9 yd from the same point. Both packs are alive until seq 31/32,
-- so every pause between seq 10 and seq 31 dead-ends at that gate on resume.
--
-- plan_clearance before this file (scope leg 4 seq 6-40): 38 errors, 29 warnings; the seq 17-19 walks pass 2.9-4.9 yd from
-- group 14. The two packs are pulled on the way in instead: leg 4 seq 10 and 11 become pulls at the stored points of seq 31 and
-- 32 with their unit rows, and seq 31/32 become moves on the ledge point of seq 9. Pool group 6 is left alone: every fight on
-- its floor woke a Threshfin nobody could reach, so seq 14 (its pull) and seq 15 become moves on the north ledge point of
-- seq 0-6 and its two unit rows go. No row is added or removed: leg 4 stays 0..53; group 5 (seq 13) and group 16 (seq 33)
-- stay where they are.
--
-- Idempotent: every row keyed by (plan, leg, seq, kind) with literal values, unit rows deleted and written again; never edit
-- this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 31;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 32;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 10;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 11;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 14;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -721.470, `y` = 4.490, `z` = -29.990, `radius` = 7.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '4810,4812', `comment` = 'pull group 14 before the approach: its pack held the seq 10 resume point 11.5 yd off (bfd-s11b-0551)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 10 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -746.680, `y` = 6.800, `z` = -29.930, `radius` = 7.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '4810,4811', `comment` = 'pull group 15 before the approach: its 4810 held the seq 10 resume point 24.8 yd off (bfd-s11b-0551 pauses 2 and 3)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 11 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -709.867, `y` = 0.000, `z` = -31.431, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'ledge (group 14/15 pulled at seq 10/11)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 31 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -709.867, `y` = 0.000, `z` = -31.431, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'ledge (group 14/15 pulled at seq 10/11)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 32 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -707.733, `y` = -35.200, `z` = -29.831, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pool group 6 left alone: its fight woke two pool-floor Threshfins 4827 (20026314 20.1 yd off; the run paused at step 287, bfd-s11b-0551)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 14 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -707.733, `y` = -35.200, `z` = -29.831, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'stay on the north ledge (pool group 6 left alone; bfd-s11b-0551)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 15 AND `kind` = 'move';
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 4, 10, 0, 4810, -723.083, 4.664, -30.033, 'pack', ''),
('blackfathom_deeps', 4, 10, 1, 4812, -719.863, 4.311, -29.950, 'pack', ''),
('blackfathom_deeps', 4, 11, 0, 4810, -744.607, 7.865, -29.947, 'pack', ''),
('blackfathom_deeps', 4, 11, 1, 4811, -748.753, 5.728, -29.916, 'pack', '');
COMMIT;
