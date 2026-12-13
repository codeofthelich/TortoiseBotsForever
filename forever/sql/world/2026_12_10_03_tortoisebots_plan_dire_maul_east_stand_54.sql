-- Dire Maul East run steps 54 and 56 (the dme-1731 run of 2026-12-09, keys AutoCc=0 StandPullPreCc=0 StallGuards=1): the
--   2026-12-08 plan's -60 -380 stand has no upper-floor ground under it. The run cleared step 53 at 17:05:18 and then stalled
--   twice: `stall:partial: 9 partial routes toward -60.0 -380.0 -4.1 without closing in 5.0 yd (the lead bot is 123.7 yd
--   away, the last move's path was partial): the routes loop, the walk is abandoned`; the walk had turned back west to the
--   opening stand -176 -337. spawns-map429.tsv has no z -4 spawn within 15 yd of -60 -380 (the upper floor is the lane
--   y -345..-365 and the satyr row y -395..-405) and the lower floor (z -54..-58) lies under it: a partial route aimed
--   there ends on the lower floor's way round.
-- The stand of run step 54 (stand pull 55: the phase lasher 4290846 13196 + the tangler formation of patrol 803009380) moves
--   to the upper-floor spawn 20300918 13022 of pull group 14 (-81.059 -345.189 -4.034), dead at step 53. Distances (2D): the
--   pull's own centre 32.3 yd (in the ranged shot), the nearest node of lane 803009380 22.7 yd, camp B 52.3 yd, the satyrs
--   20057214 (11451) 49.9 yd and 20057009 (13196) 64 yd.
-- The stand of run step 56 (stand pull 57: camp B 4290351/4290352 11462 + 4290362 11464) moves to the plan's own route
--   waypoint of seq 59 (-55 -350 -4.05): camp B's centre 27.7 yd, pull group 15's crusher 13021 38.6 yd, the satyrs 50+ yd;
--   lane 803009380 is dead by then (step 55).
-- The 2026-12-08 header's "the new pulls fire from -120 -353 and -60 -380, 22+ yd off that lane" no longer holds: the pulls
--   fire from -120 -353 and -81.06 -345.19 (pull group 53) and from -55 -350 (pull group 54).
-- Rows only: seq 54 and 56 move; the step count stays 374.
-- dire_maul_east: map 429, 4 legs, 374 steps, 94 pull groups, 304 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -81.060, `y` = -345.190, `z` = -4.034, `comment` = 'pull stand (upper floor, on mesh: was -60 -380, a stall:partial at dme-1731)' WHERE `plan` = 'dire_maul_east' AND `leg` = 0 AND `seq` = 54;
UPDATE `ai_dungeon_step` SET `x` = -55.000, `y` = -350.000, `z` = -4.050, `comment` = 'pull stand (upper floor, on mesh: was -60 -380, a stall:partial at dme-1731)' WHERE `plan` = 'dire_maul_east' AND `leg` = 0 AND `seq` = 56;
COMMIT;
