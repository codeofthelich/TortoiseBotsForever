-- blackfathom_deeps: map 48, 7 legs, 381 steps, 143 pull groups, 198 unit rows, 8 way-back rows
--
-- bfd-full9-1646 (2026-12-11, level 26): step 277 (leg 4 seq 4, the move after the group 2 fight) paused "unreachable: the lead
-- bot's way to that point crosses or ends in liquid". It was neither the liquid type (entry 13, not damaging) nor the swim flag
-- (the plan's 524288 rows and the run's "(swum)" moves): the group 2 fight had engaged a Deep Pool Threshfin 4827 again ("waiting
-- for this step's pack: 4827 100 %", re-pull 2 of 3), tank and three dps ended up in the pool, and the swim rule's 80 yd
-- wet-stretch cap (TbRunLiquid.h kSwimMaxLineYd) was hit on the pool floor at -687.9 -48.5 -36.8, 80 yd from the lead at about
-- -719 -122. The round 7 "shore" stand for group 2 (-706 -103), the run's own probe reads, sits above 4.4 yd of water (pool floor
-- -36.2), so it is not shore at all.
--
-- The spur has paused in every run since full6 (full6 step 274, full7 step 277, full8 step 276, full9 step 277), always on a
-- Threshfin: plan_clearance shows the group 1 pull 15.3 yd from the 4827 20027400 and 14.9 yd from the 4811 20027396 (joiners),
-- the walk into it 3.9/6.1 yd from the 4812s 20027398/20026324, and group 2 16.1 yd from 20027400. No dry point near group 2 is
-- 25 yd from both 4812 spawns and 20027400, and Threshfins cannot be reached on the pool floor, so the spur is left alone: the two
-- pulls and the three moves between them become plain moves on the north ledge point the party already stands on (leg 4 seq 0 and
-- seq 6, -707.733 -35.200 -29.831) and the unit rows of seq 1 and seq 3 are deleted. The three spur spawns (4809 20027397,
-- 4811 20027396, 4810 20027399) stay alive: no later row of the plan comes near them.
--
-- Idempotent: keyed by (plan, leg, seq); never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 1;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 3;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0, `param` = 0, `x` = -707.733, `y` = -35.200, `z` = -29.831, `flags` = 0, `comment` = 'spur group 1 left alone: it stands 15 yd from the pool Threshfin 20027400 and over the 4812 pool pack (bfd-full9-1646)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 1 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = -707.733, `y` = -35.200, `z` = -29.831, `flags` = 0, `comment` = 'stay on the north ledge: the spur stand at -706 -103 was over 4.4 yd of water (bfd-full9-1646)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 2 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0, `param` = 0, `x` = -707.733, `y` = -35.200, `z` = -29.831, `flags` = 0, `comment` = 'spur group 2 left alone: every fight there woke a pool Threshfin (full6-full9 pauses at steps 274-277)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 3 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = -707.733, `y` = -35.200, `z` = -29.831, `flags` = 0, `comment` = 'stay on the north ledge (the spur is left alone; bfd-full9-1646 step 277)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` IN (4, 5) AND `kind` = 'move';
COMMIT;
