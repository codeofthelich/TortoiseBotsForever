-- Stratholme (live side) leg 0: the patrol horror before pull groups 4 and 5, a second rest before group 34, group 27 plain.
--
-- The run strat-fall-2209 (2026-12-10, level 60) reached step 224 of 255 and wiped once, at step 36 (seq 36, the stand pull of
-- group 5): the gate waited for the Patchwork Horror 10414 (patrol 20053943, path 800539430) to walk off, its living lane passed
-- 4.5 yd from the pull's own units, and during the fight the tank read "nearest alive Patchwork Horror at 0.0 yd". Group 4's
-- stand was 6.8 yd off the same lane, and the horror's own pull came only at seq 44, after both fights.
-- Seq 33-35 (the walk to the stand, the full rest and the stand) take the horror's stand 3515 -3377 134.604 (today seq 41-43), and
-- seq 36 is the horror's stand pull on its loop node 3535.26 -3386.41 (22.3 yd off) with its wait_clear at seq 37. The node stays:
-- every node of its lane has a living unit or lane within 16.5 yd at seq 36, and those joiner lines are its spawn's neighbours,
-- the same rows the plan had at seq 44.
-- Seq 41-43 (the walk to the stand, the rest and the stand) and seq 45 take the group-4 pull point 3549.507 -3378.697 132.762
-- (25.7 yd from group 5's nearest unit, 32.0 yd from the 10384 civilians; the old stand 3514.929 -3372.272 was 22.1 yd from one)
-- and seq 44 pulls group 5 from 3540.460 -3348.300 130.390, a yard east of its own centre: the old centre 3539.46 -3348.3 was
-- 9.7 yd from a 10384 civilian, so the walk to the pull point ran through it; all seven unit rows lie within 8.6 yd of the shift.
-- Seq 45 walks back on the group 5 stand and seq 46 on. Group 4's walk, rest and pull (seq 38-40) stay.
-- Seq 67 was a move into the full rest at seq 68: step 68 paused at the full rest's 60 s cap with the party at 58 % mana under the
-- ordinary rest lines, so seq 67 is an ordinary rest there (flags 0) and the full rest after it then has its own 60 s.
-- Seq 199 (group 27) was a stand pull on the 800542270 node 23.4 yd from the 3561 -3061 stand, which has no sight of the patroller
-- 20054227's lap end: step 198 paused 71 s and the patroller never came. After resume the plain pull cleared with 0 deaths, so seq
-- 199 is a plain pull (flags 0, param 0); its point, radius, entries, unit rows and the wait_clear at seq 200 stay.
--
-- Idempotent: keyed by (plan, leg, seq) and (plan, leg, seq, idx); never edit this file once applied; add a newer migration.

-- stratholme_live: map 329, 3 legs, 255 steps, 57 pull groups, 221 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 3515.000, `y` = -3377.000, `z` = 134.604
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 33;

UPDATE `ai_dungeon_step` SET `x` = 3515.000, `y` = -3377.000, `z` = 134.604
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 34;

UPDATE `ai_dungeon_step` SET `x` = 3515.000, `y` = -3377.000, `z` = 134.604
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 35;

UPDATE `ai_dungeon_step` SET `x` = 3535.260, `y` = -3386.410, `z` = 132.376, `radius` = 8.000, `param` = 12, `flags` = 8192,
`timeout_s` = 0, `entries` = '10414',
`comment` = 'patrol horror (20053943): stand pull first, before pull groups 4 and 5 whose fights its lap crosses (strat-fall-2209 step 36); centre on its loop node 22.3 yd from the stand (path 800539430)'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 36;

DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 36;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('stratholme_live', 0, 36, 0, 10414, 3504.970, -3312.300, 130.530, 'pack', '');

UPDATE `ai_dungeon_step` SET `kind` = 'wait_clear', `entry` = 0, `x` = 3515.000, `y` = -3377.000, `z` = 134.604,
`radius` = 8.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 205, `entries` = '',
`comment` = 'wait for the patroller 20053943 (path 800539430): its stand pull goes out within a loop; the wait holds up to 205 s'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 37;

UPDATE `ai_dungeon_step` SET `x` = 3549.507, `y` = -3378.697, `z` = 132.762
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 41;

UPDATE `ai_dungeon_step` SET `x` = 3549.507, `y` = -3378.697, `z` = 132.762
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 42;

UPDATE `ai_dungeon_step` SET `x` = 3549.507, `y` = -3378.697, `z` = 132.762
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 43;

UPDATE `ai_dungeon_step` SET `x` = 3540.460, `y` = -3348.300, `z` = 130.390, `radius` = 9.500, `param` = 0, `flags` = 8192,
`timeout_s` = 0, `entries` = '10381,10382,10390,10391',
`comment` = 'pull group 5; stand pull (after the patrol horror, strat-fall-2209)'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 44;

DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 44;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('stratholme_live', 0, 44, 0, 10381, 3539.780, -3343.310, 129.697, 'pack', ''),
('stratholme_live', 0, 44, 1, 10382, 3534.210, -3345.590, 130.653, 'pack', ''),
('stratholme_live', 0, 44, 2, 10390, 3544.590, -3340.910, 129.432, 'pack', ''),
('stratholme_live', 0, 44, 3, 10390, 3535.890, -3351.380, 131.246, 'pack', ''),
('stratholme_live', 0, 44, 4, 10390, 3540.670, -3351.090, 130.451, 'pack', ''),
('stratholme_live', 0, 44, 5, 10391, 3537.680, -3355.870, 131.341, 'pack', ''),
('stratholme_live', 0, 44, 6, 10391, 3543.400, -3349.950, 129.913, 'pack', '');

UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 3549.507, `y` = -3378.697, `z` = 132.762,
`radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'back on the group 5 stand'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 45;

UPDATE `ai_dungeon_step` SET `kind` = 'rest', `flags` = 0,
`comment` = 'rest to the ordinary lines first, where the last fight ended; the full rest after it then has its own 60 s (strat-fall-2209 step 68: the cap ran out at 58 % mana)'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 67;

UPDATE `ai_dungeon_step` SET `flags` = 0, `param` = 0,
`comment` = 'pull group 27: a plain pull (the 3561 -3061 stand has no sight of the 20054227 lap end, strat-fall-2209 step 198; the plain pull after resume cleared with 0 deaths)'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 199;
COMMIT;
