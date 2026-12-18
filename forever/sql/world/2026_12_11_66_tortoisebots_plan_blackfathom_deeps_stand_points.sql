-- blackfathom_deeps: map 48, 7 legs, 381 steps, 145 pull groups, 201 unit rows, 8 way-back rows
--
-- bfd-full8-0401 (2026-12-11, level 26): the leg 4 seq 2 stand on the dry point (-716.800 -90.933 -29.831) stood 13.2 yd (2D)
-- from the 4812 spawn 20026324 and 10.6 yd from 20027398 (both on the pool floor 7.6 yd below), so that pack is awake at the range
-- the stand pull of group 2 waits at. The 25 yd circles of those two spawns and of the wandering 4827 20027400
-- (-726.514 -118.253 -36.898) cover the whole dry causeway between the pool-edge point and group 2 (the closest point on the walk
-- from seq 1 to the pull, -721.240 -105.550, is 12.9 yd from 20027400), so the stand steps 15.4 yd east of seq 1 onto the shore:
-- (-706.000 -103.000 -30.080), 25.6 yd from 20027400, 26.4 and 29.0 yd from the two 4812 spawns, and 30.4 yd from group 2's own
-- 4811 (36.2 from the 4810). That is past a 30 yd weapon's ranged opening (28.5 yd of it in shot), so the gate finds group 2's
-- static units out of shot and seq 3 pulls them plainly from the shore point; the pack is still fought 26 yd from the 4812 spawns.
--
-- Leg 5 seq 14 (the group 8 stand) moves 1.5 yd north, from the group 7 spot to (-838.000 -106.800 -25.790): 25.4 yd from the
-- wandering Elementalist 20027423 (24.0 at the old spot) and 41.0 yd from the lane 800274280; group 8's 4813 stays 19.6 yd out.
--
-- Idempotent: keyed by (plan, leg, seq, the old point); never edit this file once applied; add a newer migration.

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -706.000, `y` = -103.000, `z` = -30.080, `flags` = 0, `comment` = 'stand for pull group 2: the shore east of the pool edge, 25.6 yd from the wandering Threshfin 20027400 and 26.4/29.0 yd from the two 4812 spawns (the causeway between the water packs is inside both 25 yd)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 2 AND `kind` = 'move' AND ABS(x - (-716.800)) < 0.01 AND ABS(y - (-90.933)) < 0.01;
UPDATE `ai_dungeon_step` SET `comment` = 'pull group 2: stand pull from the shore point (seq 2), the fight held off the Threshfin pool edge (bfd-full8-0401 step 276)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 3 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = -838.000, `y` = -106.800, `z` = -25.790, `flags` = 0, `comment` = 'stand for pull group 8: 1.5 yd north of the group 7 spot, 25.4 yd from the wandering Elementalist 20027423 and 41 yd from the 4813 lane 800274280 (bfd-full8-0401 step 342: tank and healer died at the group 8 spot)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 5 AND `seq` = 14 AND `kind` = 'move' AND ABS(x - (-838.000)) < 0.01 AND ABS(y - (-108.300)) < 0.01;
COMMIT;
