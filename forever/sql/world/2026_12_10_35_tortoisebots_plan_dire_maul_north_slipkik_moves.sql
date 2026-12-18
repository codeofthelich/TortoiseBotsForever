-- dire_maul_north: map 429, 5 legs, 166 steps, 70 pull groups, 243 unit rows (no step added or dropped)
--
-- The live run dmn-full4-0235 (2026-12-10, level 58) stopped at step 136 with two identical 300 s pauses six minutes apart:
-- step 137 (leg 2 seq 20) could not fight boss 14323 (Guard Slip'kik) because he cannot be attacked on this core (an event or
-- his spawn flags hold him), and the step waited for an open unit that can never be pulled. Step 126 (leg 2 seq 10) had already
-- stopped at his pull group 4 for the same reason. His 23-node lane 800843780 loops the whole leg 2 hall and he joined no fight
-- in the run, and nothing after him needs him dead (no door or object row in leg 2 after seq 20), so leaving him is safe.
--
-- The fix: leg 2 seq 10 (pull group 4, its one 14323 unit row deleted) and seq 20 (boss 14323) become plain move rows on the
-- point of the row before them (seq 9 545.0 560.0 -25.3 and seq 19 543.467 576.8 -25.295), so the party walks through the hall
-- and waits for nothing; the leg row and the boss row (429, 14323) stay as they are.
--
-- Idempotent: keyed by (plan, leg, seq); never edit this file once applied; add a newer migration.
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0.000, `param` = 0, `flags` = 0,
`x` = 545.000, `y` = 560.000, `z` = -25.300,
`comment` = 'Guard Slip''kik left alone: he cannot be attacked here (dmn-full4-0235)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` = 10;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0.000, `param` = 0, `flags` = 0,
`x` = 543.467, `y` = 576.800, `z` = -25.295,
`comment` = 'Guard Slip''kik left alone: he cannot be attacked here (dmn-full4-0235)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` = 20;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 2 AND `seq` = 10;
COMMIT;
