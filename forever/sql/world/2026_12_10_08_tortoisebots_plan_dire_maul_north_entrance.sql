-- dire_maul_north: step 0 is the instance entrance, not pull group 0's Gordok Brute. Idempotent.
--
-- The run teleports the party to the plan's step 0 point, and the live run dmn-full-1811 (2026-12-09, level 58) found leg 0
-- seq 0 ('to') on the spawn of pull group 0's Gordok Brute 11441 (293.430 22.677 -3.833, the same point as the pack's pull
-- row at seq 1): the tank died at t=0 before the first tick, then 17 deaths, 0 kills, one wipe and two pauses at step 1
-- ("a back-off: 8 member deaths ... step 1 (293.4 22.7 -3.8)", "wipe loop ... step 1"), furthest step 0.
--
-- The instance entrance (the areatrigger 3189 landing, 254.920 -19.463 -2.560) is 57 yd from the nearest unit row of the plan
-- and 56 yd from pull group 6's loop end, and the walk from it to the seq 1 pull point 290.410 34.900 -3.500 and to seq 2
-- (303.500 11.500 -3.700) is a complete navmesh path, 0.18 yd off the mesh (forever/data/dire-maul-north-mesh-points.tsv).
--
-- Only step 0 moves: seq 1 (pull group 0, plain pull, radius 13.6) stays and is walked to from the entrance by the run; the
-- plan has 5 legs, 166 steps, 71 pull groups, 244 unit rows, unchanged.
--
-- Idempotent (a plain UPDATE of one row). Never edit this file once applied; add a newer migration.
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 254.920, `y` = -19.463, `z` = -2.560,
`comment` = 'instance entrance (areatrigger 3189 landing), 57 yd from pull group 0'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 0;
COMMIT;
