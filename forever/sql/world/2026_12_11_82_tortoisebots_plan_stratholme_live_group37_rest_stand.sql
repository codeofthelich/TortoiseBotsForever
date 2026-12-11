-- Stratholme (live side) leg 0: group 37's rest back on the group 32 stand, its stand out of the cadavers' wander.
--
-- The run strat-r6a-2244 (2026-12-11, level 58) rested at 3703 -3276 129.466 for the pull of group 37 (seq 107-109), 26.4 yd from
-- two of the group's seven units: the Mangled Cadaver 10382 spawn 20052210 and the 10391 spawn 20053164, both random wanderers
-- (movetype 1), whose wander the spawn list carries no radius for. 25 s into the rest the log read "Rarog running back with 7
-- attackers": the whole group came to the resting party, 3 deaths in 60 s (the Mangled 10382, the Ravaged 10381), 6 by 22:04 (the
-- Broken Cadaver 10383 too, the cadavers' death spawn), 0 kills, and the run never left seq 109.
-- Seq 107 and 108 take the seq 103-105 stand 3676 -3292 128.227 (the party's own rest before group 32, which dies there at seq 106),
-- 57.6 yd from group 37: the walk back and the full rest happen on ground 57.6 yd from the pack's units and 35 yd or more from
-- every other living hostile unit. Seq 109 is the pull's stand 3699.760 -3277.920 129.317, 0.88 of the way from that stand to the
-- old point on the same street: 30.1 yd from the wanders' two cadavers, 34.8 yd from the group's next unit, 71.2 yd from the next
-- living unit (the 10424 spawn 20054207 of seq 114), 32.7 yd from the 10384 citizens, and 25 yd or more from every living patrol
-- lane. The walk between the two points passes no living unit closer than 30.1 yd.
-- Seq 110 (the pull) and every unit row are unchanged.
--
-- Idempotent: keyed by (plan, leg, seq, kind) and the old point; never edit this file once applied; add a newer migration.

-- stratholme_live: map 329, 3 legs, 255 steps, 57 pull groups, 221 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 3676.000, `y` = -3292.000, `z` = 128.227,
`comment` = 'back on the group 32 stand: 57.6 yd from group 37 (at 3703 -3276, 26.4 yd from its wandering cadavers, the rest drew all seven, strat-r6a-2244)'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 107 AND `kind` = 'move' AND ABS(`x` - (3703.000)) < 0.01 AND ABS(`y` - (-3276.000)) < 0.01;

UPDATE `ai_dungeon_step` SET `x` = 3676.000, `y` = -3292.000, `z` = 128.227,
`comment` = 'rest to the full lines before pull group 37, 57.6 yd from it (no fight forward past the stand)'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 108 AND `kind` = 'rest' AND ABS(`x` - (3703.000)) < 0.01 AND ABS(`y` - (-3276.000)) < 0.01;

UPDATE `ai_dungeon_step` SET `x` = 3699.760, `y` = -3277.920, `z` = 129.317,
`comment` = 'pull group 37 stand: 30.1 yd from its nearest cadavers 20052210/20053164 (wanderers), every other living unit 71 yd or more; on the road from the group 32 stand (strat-r6a-2244)'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 109 AND `kind` = 'move' AND ABS(`x` - (3703.000)) < 0.01 AND ABS(`y` - (-3276.000)) < 0.01;
COMMIT;
