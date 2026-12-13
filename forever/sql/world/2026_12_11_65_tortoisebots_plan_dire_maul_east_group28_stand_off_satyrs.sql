-- Dire Maul East, the dme-r7b-0638 run of 2026-12-11 (level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1): step 228 reached,
--   0 wipes, 0 pauses, 2 deaths.
--   Step 218 (leg 1 seq 19) was the stand 5 -406 -58.55: the party arrived on it at t=942, the rest began at t=943 and the
--   run note turned to "fighting" at t=946, before any stand-pull order. The stand is 20.0 yd from satyr 11453 4290271 and
--   23.5 yd from rogue 11452 4290263, inside their aggro: group 28 woke on the stand during the rest and the priest died to
--   the rogue at -20.1 -397.8. plan_clearance flagged the stand too (error leg 1 seq 19 stand: 23.8 yd from the living lane
--   800843820). The stand moves 60 % of the way along the plan's own walk from seq 17 (25 -400 -58.0) to 13 -403.6 -58.33,
--   25.6 yd from 4290271 and 30.1 yd from 4290263, inside the tank's shot, and the pull stands from it.
-- Rows: 379 steps, 94 pull groups, 304 unit rows; two step rows updated, nothing added or dropped.
-- Idempotent: keyed by (plan, leg, seq, kind, the old point); never edit this file once applied; add a newer migration.
-- dire_maul_east: map 429, 4 legs, 379 steps, 94 pull groups, 304 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 13.000, `y` = -403.600, `z` = -58.330,
`comment` = 'pull stand for group 28: 25.6 yd from satyr 4290271 and 30.1 yd from rogue 4290263, on the walk from 25 -400 (from 5 -406 the camp woke at 20.0 yd during the rest, dme-r7b-0638)'
WHERE `plan` = 'dire_maul_east' AND `leg` = 1 AND `seq` = 19 AND `kind` = 'move' AND ABS(`x` - 5.0) < 0.01 AND ABS(`y` - (-406.0)) < 0.01;
UPDATE `ai_dungeon_step` SET
`comment` = 'pull group 28; stand pull from 13 -403.6 (25.6 yd from 4290271) with satyrs 4290263/4290271 (they stand 8.8-14.7 yd from the camp: one fight; dme-r7b-0638)'
WHERE `plan` = 'dire_maul_east' AND `leg` = 1 AND `seq` = 20 AND `kind` = 'pull' AND ABS(`x` - (-21.6)) < 0.01 AND ABS(`y` - (-393.5)) < 0.01;
COMMIT;
