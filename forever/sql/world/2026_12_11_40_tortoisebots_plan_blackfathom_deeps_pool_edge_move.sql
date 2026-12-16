-- blackfathom_deeps: map 48, 7 legs, 381 steps, 145 pull groups, 201 unit rows, 8 way-back rows
--
-- bfd-full7-0015 (2026-12-10/11, level 26): step 277 (leg 4 seq 4, the walk after pull group 2) stood at -725.333 -106.667,
-- 13.6 yd (3D) from the wandering Deep Pool Threshfin 20027400 (spawn -726.514 -118.253 -36.898, movetype 1), so the party
-- walked onto the pool edge over it and the step paused three times ("a fight lasted more than 180 s and no engaged unit lost hp
-- in 60 s, kept on by entry 4827 at 96-100 %") while nobody could hit the fish on the pool floor. The dry point of seq 5
-- (-716.800 -90.933 -29.831, walked in every run) stands 29.9 yd from that spawn and 22.7 yd from 20026314, and the straight walk
-- from the seq 3 pull point never comes closer to 20027400 than 16.9 yd. Only this row moves; seq 2, 3, 5 and 6 stay.
-- Idempotent: keyed by (plan, leg, seq, the old point); never edit this file once applied; add a newer migration.

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'off the pool edge: 29.9 yd from the wandering Threshfin 20027400 (the old point stood 13.6 yd over it; bfd-full7-0015)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 4 AND `kind` = 'move' AND ABS(x - (-725.333)) < 0.01 AND ABS(y - (-106.667)) < 0.01;
COMMIT;
