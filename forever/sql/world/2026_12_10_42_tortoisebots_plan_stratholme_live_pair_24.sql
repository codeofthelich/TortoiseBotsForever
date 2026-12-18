-- Stratholme (live side) leg 0: the hall's last pull is the static 10420 pair at its spawn, pulled from the 3646 -3114 stand.
--
-- The run strat-full2-0941 (2026-12-10) stopped at steps 174-175: seq 175 was a stand pull whose centre sat on the north node
-- 3642.43 -3076.25 of path 800540530, 25.8 yd from the 3659 -3096 stand, so the party waited 600 s for the pack to come into
-- sight ("the pack's formation is alive but did not come within sight of the stand in 600 s").
-- Its two 10420 units are the static pair 20054089 and 20054116 (one formation, movetype 0): they never move and stood 44-47 yd
-- from that stand, so they never came, and the wait_clear after it then paused three times on their two spawns.
-- The walk, rest and stand before it (seq 172-174) move to 3646 -3114 134.940, the spot the plan walked and pulled from at seq
-- 164-166 (Malor's house spawn 28.0 yd off, the nearest lane 27.8 yd); seq 175 is now the pair's stand pull on the middle of their
-- spawns (3600.59 -3109.125, radius 6.0), with the two patrollers 10418 20054053 and 10419 20054081 riding along as patrol rows.
-- Seq 176's wait_clear stays: it guards the pair's spawns the same way.
--
-- Idempotent: keyed by (plan, leg, seq) and (plan, leg, seq, idx); never edit this file once applied; add a newer migration.
--
-- `idx` is tinyint unsigned: `idx - 1` is a bigint unsigned subtraction, so on the row with idx 0 it aborts the update with
-- error 1690 (BIGINT UNSIGNED value is out of range). The guards cast the column to signed before subtracting.

-- stratholme_live: map 329, 3 legs, 255 steps, 57 pull groups, 221 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 3646.000, `y` = -3114.000, `z` = 134.940
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 172;

UPDATE `ai_dungeon_step` SET `x` = 3646.000, `y` = -3114.000, `z` = 134.940
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 173;

UPDATE `ai_dungeon_step` SET `x` = 3646.000, `y` = -3114.000, `z` = 134.940
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 174;

UPDATE `ai_dungeon_step` SET `x` = 3600.590, `y` = -3109.125, `z` = 134.163, `radius` = 6.000, `param` = 0,
`comment` = 'pull group 24: the static 10420 pair (formation 20054089) at its spawn, stand pull from 3646 -3114; the two patrollers ride along as patrol rows (strat-full2-0941 steps 174-175)'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 175;

UPDATE `ai_dungeon_step_unit` SET `role` = 'patrol'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 175 AND ABS(CAST(`idx` AS SIGNED) - 0) < 0.5;

UPDATE `ai_dungeon_step_unit` SET `role` = 'patrol'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 175 AND ABS(CAST(`idx` AS SIGNED) - 1) < 0.5;
COMMIT;
