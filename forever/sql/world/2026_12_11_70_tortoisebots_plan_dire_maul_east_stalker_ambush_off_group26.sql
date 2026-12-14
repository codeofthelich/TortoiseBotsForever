-- Dire Maul East, the dme-full5-1450 full run of 2026-12-11 (level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1): PLAN DONE
--   379/379, 94/94 pulls, 0 wipes, 4 deaths; two at step 220 (leg 1 seq 22), the ambush for Shadowstalker 11456
--   spawn 20084036 at -57.4 -401.56 (flags 1, radius 5).
--   The walk to it (seq 21, -12.24 -395.593) passed 22.0 yd from Hydrospawn's lane 800843820 (seq 21 itself 24.9 yd off
--   it): Hydrospawn 13280 and two Hydrolings joined the walk, and after the hold the ambush fight ran into group 26 (the
--   six satyrs of leg 1 seq 24), whose rogue 11452 killed the priest and the tank at -50.1 -407.4 and -51.2 -405.9. The
--   ambush point stood 22.3 yd from group 26's 20081661, and the stalker's own lane 800840360 runs west into group 26.
--   The approach moves to -25 -390 (group 28's dead camp, 29.2 yd from Hydrospawn's lane; the walks either side 25.4 and
--   25.45 yd off it) and the ambush to -48 -400.32 with radius 11: 9.5 yd east of the spawn (inside the radius, so the run
--   waits for the patroller on the spot instead of going to it on the west part of its lane), 31.2 yd from group 26 and
--   26.3 yd from Hydrospawn's lane. The unit row (1,22,0) stays (it matches the spawn), as do the flags and entries.
-- Rows: 379 steps, 94 pull groups, 304 unit rows; two step rows updated, nothing added or dropped.
-- Idempotent: keyed by (plan, leg, seq, kind, the old point); never edit this file once applied; add a newer migration.
-- dire_maul_east: map 429, 4 legs, 379 steps, 94 pull groups, 304 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -25.000, `y` = -390.000, `z` = -58.610,
`comment` = 'approach path for the stalker ambush, through group 28''s dead camp: 29.2 yd from Hydrospawn''s lane 800843820, the walks either side of it 25.4 yd (from -12.24 -395.59 the walk passed 22.0 yd from the lane and Hydrospawn joined, dme-full5-1450)'
WHERE `plan` = 'dire_maul_east' AND `leg` = 1 AND `seq` = 21 AND `kind` = 'move' AND ABS(`x` - (-12.24)) < 0.01 AND ABS(`y` - (-395.593)) < 0.01;
UPDATE `ai_dungeon_step` SET `x` = -48.000, `y` = -400.320, `z` = -58.390, `radius` = 11.0,
`comment` = 'pull group 27: ambush for Shadowstalker 11456 20084036 at -48 -400.32, 9.5 yd east of its spawn (radius 11), 31.2 yd from group 26''s 20081661 and 26.3 yd from Hydrospawn''s lane (at -57.4 -401.56 group 26 joined, dme-full5-1450)'
WHERE `plan` = 'dire_maul_east' AND `leg` = 1 AND `seq` = 22 AND `kind` = 'pull' AND ABS(`x` - (-57.4)) < 0.01 AND ABS(`y` - (-401.56)) < 0.01;
COMMIT;
