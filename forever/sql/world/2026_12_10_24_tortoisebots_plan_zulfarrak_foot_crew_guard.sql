-- zulfarrak: step 260 of the zf-stairs2-0040 live run (try 2, 2026-12-10, level 48). The stairs event passed there (hold 260 read
-- "event done: data 1 reads 7 (35 of 35 down)" at t=295, the tank 19 yd off), but the tank had died at t=270 and the party rested at
-- the ramp head at t=341 and t=390 (all out of combat, 1886.9 1295.4 48.2) while Bly's crew fought the last phase at the stairs'
-- foot; at t=397 the run paused "Weegli Blastfuse is dead: the End Door cannot be opened (respawn in about 5 h)". Between data 1 at
-- 7 (wave 3 up) and 8 (the event done) no row guarded the crew, and without Weegli steps 270-286 (his gossip, the End Door, Ukorz)
-- cannot be done.
--
-- Leg 14 seq 0 was a plain move to (1885 1232 12.6); it is now the crew-guard hold at the stairs' foot, on leg 15 seq 1's point
-- (1877.5 1199.6 8.9) with its radius 30: the row walks the party there, fights what the crew fights (kPlanFlagCrewGuard, item 7607
-- = Weegli, the key NPC) and ends when data 1 reads 8 or more. Final plan's counts: 287 steps, 139 unit rows (leg 14 keeps its 7 rows).
--
-- Idempotent: one UPDATE keyed by (plan, leg, seq, kind 'move' or 'hold'); never edit this file once applied; add a newer migration.

UPDATE `ai_dungeon_step` SET `kind` = 'hold', `entry` = 1, `x` = 1877.500, `y` = 1199.600, `z` = 8.900, `radius` = 30,
`item` = 7607, `param` = 8, `flags` = 35651592, `timeout_s` = 600, `entries` = '7787,7788,7789,8876,8877',
`comment` = 'crew-guard hold at the stairs'' foot until data 1 reads 8: the crew and Weegli fight the last phase here (zf-stairs2-0040: the party rested at the ramp head and Weegli died)'
WHERE `plan` = 'zulfarrak' AND `leg` = 14 AND `seq` = 0 AND `kind` = 'move';
