-- sunken_temple (map 109), leg 0 seq 45 (global step 45), after st-full5-1109 (level 54, AutoCc=0, StandPullPreCc=0,
-- StallGuards=1, LosPull=1, plan + st-r9 + st-r10): 3 pauses at step 45, all "waited 490 s; 8311 spawn 1090122 still alive at
-- the spawn this wait guards". The two 5708 patrollers were dead; the guard was the Slime Maggot 8311 spawn 1090122 (MovementType 1,
-- wander 2 yd, -380.655 48.423 -148.718), 3.75 yd from the wait point: inside radius 3 + kSpawnOwnTolYd 1, so the glue's radius
-- scan (TbRunFacts.cpp SpawnsAroundOnMap) bound it, and no row pulls it. st-full4 passed: it died in the patroller fight there.
-- Fix: radius 3.0 -> 1.5 (bind <= 2.5 yd; the maggot's wander keeps it >= 1.75 yd from the point, so it never counts). The
-- patrollers stay bound by the seq 44 pull row's unit rows; nothing else spawns within 12 yd. One row, idempotent.
-- sunken_temple: map 109, 8 legs, 4357 steps, 101 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `radius` = 1.500, `comment` = 'wait for the two Spawn of Hakkar patrollers (paths 800345200, 800336210: the ~606 yd ring) at lap node 9 and pull each as it walks by; radius 1.5 leaves the Slime Maggot 1090122 (3.75 yd) unbound (st-full5)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 45 AND `kind` = 'wait_clear';
COMMIT;
