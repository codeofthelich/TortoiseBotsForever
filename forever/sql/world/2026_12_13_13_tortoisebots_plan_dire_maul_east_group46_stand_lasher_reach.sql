-- Dire Maul East, dme-w2-0251 and dme-full6-0845 (level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1): the step 176 stand pull
--   of group 46 was taken from -60 -455, 26.7 yd from Phase Lasher 13196 and 36.1 yd from Fel Lash 13197; both spawns are
--   10.0 yd apart, so they always come together, and the lasher's volleys killed the priest in three runs (dme-w2 chased the
--   Fel Lash with the fallback focus; dme-full6 fought both elites at the stand). The stand moves to the midpoint of the old
--   stand and the seq 177 point (the 13196 spawn): 13.4 yd from the Phase Lasher (inside the 15 yd kill_first reach), 22.7 yd
--   from the Fel Lash, group 47 34+ yd and Hydrospawn's lane 800843820 29.6 yd.
-- Idempotent: UPDATE by (plan, leg, seq, kind); never edit this file once applied; add a newer migration.
-- dire_maul_east: map 429, 4 legs, 379 steps, 94 pull groups, 304 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -48.035, `y` = -460.965, `z` = -58.420,
`comment` = 'pull group 46 stand: midway between the old stand -60 -455 and the 13196 spawn, the Phase Lasher 13.4 yd off (kill_first reach), the Fel Lash 22.7, group 47 34+ (dme-w2, dme-full6)'
WHERE `plan` = 'dire_maul_east' AND `leg` = 0 AND `seq` = 175 AND `kind` = 'move';
COMMIT;
