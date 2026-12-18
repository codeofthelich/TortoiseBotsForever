-- Dire Maul West (dire_maul_west), leg 2: the two walks along the east upper gallery keep 25 yd off pull groups 8 and 9.
-- Segment run dmw-r4s-1755 (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=1, steps 137-360), step 360: the walk
-- (2,129) -> (2,130) back to the ramp passed 16.9 yd from 11477 20300134 of pull group 9 (and about 20 yd from group 8), the
-- party was pulled and three death rounds followed at 18:13-18:15Z: Eldreth Sorcerer 11470 x9, Eldreth Seether 11469 x4,
-- Rotting Highborne 11477 x1, deaths at x 84-113 y 547-573 inside both packs' spots; the run backed off, paused and stopped
-- (28 member deaths, 6 pauses). Both packs stand alive on the north side of that gallery until leg 3, where (3,21) and (3,22)
-- own them. The eastward walk 332-334 uses the south line 8.962 538.052 -> 66.881 538.626 -> 124.8 539.2 -> 126.215 534.028
-- and keeps 27.2 / 25.3 / 35.4 yd; it went through with 0 deaths. These four rows take the same south line.
-- plan_clearance did not flag step 360 because its walk tier is 15 yd; the plan test pins 25 yd for these walks.
--
-- Old -> new (leg 2, kind move; no other column changes, no seq moves, the plan stays 611 rows):
--   seq 122 (step 352): 127.572 540.348 28.761 -> 124.8 539.2 29.83        (the (2,104) point)
--   seq 123 (step 353):  53.119 547.507 28.682 -> 66.881 538.626 28.682    (the (2,103) point)
--   seq 129 (step 359):  40.545 552.545 28.682 -> 66.881 538.626 28.682    (the (2,103) point)
--   seq 130 (step 360): 127.572 540.348 28.761 -> 124.8 539.2 29.83        (the (2,104) point)
-- Minimum flat distance to the ten units of groups 8 and 9: 35.4, 25.3, 27.2, 27.0, 25.3, 35.4 yd (old 19.3 and 16.9 yd).
-- Idempotent: four UPDATEs keyed by plan/leg/seq/kind; never edit this file once applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 611 steps, 113 pull groups, 300 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 124.800, `y` = 539.200, `z` = 29.830, `comment` = 'east gallery walk west: the south line, 25 yd or more off pull groups 8 and 9 (dmw-r4s-1755 step 360)' WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` = 122 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = 66.881, `y` = 538.626, `z` = 28.682, `comment` = 'east gallery walk west: the south line, 25 yd or more off pull groups 8 and 9 (dmw-r4s-1755 step 360)' WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` = 123 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = 66.881, `y` = 538.626, `z` = 28.682, `comment` = 'east gallery walk back: the south line, 25 yd or more off pull groups 8 and 9 (dmw-r4s-1755 step 360: 16.9 yd, 3 wipes)' WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` = 129 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = 124.800, `y` = 539.200, `z` = 29.830, `comment` = 'east gallery walk back: the south line, 25 yd or more off pull groups 8 and 9 (dmw-r4s-1755 step 360: 16.9 yd, 3 wipes)' WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` = 130 AND `kind` = 'move';
COMMIT;
