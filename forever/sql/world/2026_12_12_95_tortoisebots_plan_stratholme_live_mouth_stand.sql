-- Stratholme (live side) leg 0: the middle pair of pairs' stand moves into the hall's east mouth.
--
-- The run strat-r8b-1054 (2026-12-12, level 58, from global step 107) wiped at global step 166: the stand of the hall's middle
-- pair of pairs (leg 0 seq 167) at 3646 -3114 134.94 reported "stand-pull-no-los step=166 stand 3646.0 -3114.0 134.9 has no
-- line of sight to 10418 (23.6 yd)", and the stand pull then opened 24.5 yd further in, at 3645.9 -3089.5 134.1.
-- That open point is 12.8 yd from the lane the group-24 patrol pair walks (10418 20054053 on path 800540530 and 10419 20054081
-- on path 800540810, 3602 -3105 <-> 3645 -3080), so the pair came with the pack: 3x 10418, 3x 10419 and 5 Summoned Water
-- Elementals (10955), 12 deaths and a wipe; the patrol gate cleared the patrol against the stand, not against the open point.
-- Seq 164-166 take the corner of the walk hop (0,168) just inside the east mouth, 3652 -3106.4 134.14: 29.4 yd from the pair's
-- nearest unit 20054068 (inside the tank's 29 yd shot), 30.2 yd from lane 800540530 and 25.0 yd from lane 800540810.
-- Every other living unit stays 30.2 yd or more away (the north trio's 20054088), Malor 11032 spawn 20052122 37.1 yd and the
-- static 10420 pair of group 24 50 yd or more; the pull row, every unit row and the group-24 rows (0,172)-(0,174) stay.
-- plan_clearance reports the same errors as before, whole plan and leg 0 seq 160-176, and the moved rows add none.
--
-- Idempotent: keyed by (plan, leg, seq); never edit this file once applied; add a newer migration.

-- stratholme_live: map 329, 3 legs, 255 steps, 57 pull groups, 221 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 3652.000, `y` = -3106.400, `z` = 134.140
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 164;

UPDATE `ai_dungeon_step` SET `x` = 3652.000, `y` = -3106.400, `z` = 134.140
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 165;

UPDATE `ai_dungeon_step` SET `x` = 3652.000, `y` = -3106.400, `z` = 134.140
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 166;
COMMIT;
