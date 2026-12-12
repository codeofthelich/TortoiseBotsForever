-- Maraudon (orange) plan after live run maro-full9-1628 (issue #946, 2026-12-11): group 12 is pulled from a dry stand south of the
--   pool, not from the rest spot across it.
-- Step 37 (leg 0 seq 37, a plain pull of group 12 = one Barbed Lasher 12219 at 926.69 -312.43 -49.71) was pulled from the rest spot
--   896.9 -313.1 -48.1, 29.8 yd off, and the straight line between them runs through the pool the sludge fix models: it passes 0.1 yd
--   from a wet rim cell and 4.2 yd from the pool point 917.3 -308.4, and the rest spot is 6.0 yd from the deep cell 902.9 -313.1
--   (1.9 yd deep). The lasher ran in across the pool, the tank's melee and "tank face away" moved it into the water (its log reads
--   water=1 under=1 swim=1 from 15:57:23) and the fight ended at step 38 with the tank 3.4 yd under the surface at 910.5 -313.8
--   -53.6; the next move was refused ("cmd move 917.6 -337.3 -49.4 refused: unreachable: ... crosses or ends in liquid"), the party
--   rested where it stood under water and six bots drowned ("killed by the environment", full health at the pause, about 55-60 s
--   later = breath). maro-full8 happened to fight group 12 on the dry side; the rows left it to chance.
-- Step 35 (leg 0 seq 35, the ordinary rest at 896.9 -313.1 -48.1) becomes the full rest; the full-rest row (seq 36) becomes the
--   move to the dry stand 907.48 -325.02 -48.77: 0.007 yd off the segment from the seq 27 point (902.9 -319.1 -49.3) to the seq 28
--   point (909.0 -327.0 -48.6), 22.97 yd (2D) from the lasher, 22.75 yd from every segment of the Spewed Larva's closed lap
--   800541270, 6.09 yd from the nearest wet rim cell (908.9 -319.1, 0.2 deep) and 19.3 yd from the pool point. The line from the
--   stand to the lasher passes 4.17 yd from every wet rim cell, 4.68 yd from every deeper-than-wade cell and 8.51 yd from the pool
--   point; the hop from the rest spot to the stand keeps 4.49 yd off the rim cells and 18.4 yd off the point, the hop from the stand
--   to the seq 38 approach point 6.09 and 19.3 yd. The plan's own AuthoredApproach (runtime/DungeonRunPolicy.h) reads seq 36 as the
--   pull's stand (a move row right before the pull in the same leg); the pull stays a plain pull (no 8192). No unit row changes.
-- Idempotent: every UPDATE is keyed by (plan, leg, seq, kind) with fixed values, so a second run writes the same rows; never edit
--   this file once applied; add a newer migration.
-- maraudon_orange: map 349, 7 legs, 869 steps, 139 pull groups, 397 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = 896.900, `y` = -313.100, `z` = -48.100, `radius` = 0, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines before the pull, off the larva lap (maro-full9-1628: the ordinary rest row became the move to the group 12 stand)' WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 35 AND `kind` = 'rest';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 907.480, `y` = -325.020, `z` = -48.770, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull stand south of the pool: 23.0 yd from group 12, 22.7 yd from the larva lap 800541270, on the dry line between seq 27 and 28; the line to the lasher keeps 4.7 yd off the deep pool (maro-full9-1628 step 37: the pull across the pool ended under water)' WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 36 AND `kind` = 'rest';
UPDATE `ai_dungeon_step` SET `comment` = 'pull group 12 (from the stand south of the pool, 23.0 yd off)' WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 37 AND `kind` = 'pull';
COMMIT;
