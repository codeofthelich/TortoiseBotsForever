-- Stratholme (live side) leg 0: drop the stand pull of Malor the Zealous (11032, spawn 20052122) and its unit row.
-- The run strat-live-full-1814 (2026-12-09) found no line of sight from the stand at 3641.0 -3144.0 136.2 to him (23.3 yd); the tank
-- then walked round to the post-boss hall (52.0 yd from the stand) and opened there. He stays in his house and never fought, while the
-- hall packs that open woke (owned by seq 163, 167 and 171) killed four bots, and a second open 54.1 yd from the stand cost four more
-- and a full wipe return.
-- The walk, full rest and stand before seq 159 stay and are the rest before the hall pull; the plan header's kill_first keeps 11032.
-- Idempotent: keyed by (plan, leg, seq); never edit this file once applied; add a newer migration.

-- stratholme_live: map 329, 3 legs, 255 steps, 57 pull groups, 221 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 159;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 159;
COMMIT;
