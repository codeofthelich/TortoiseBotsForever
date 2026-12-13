-- Dire Maul East, the dme-r6b2-0316 run of 2026-12-11 (level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1): step 228 reached,
--   0 wipes, 3 deaths.
--   Step 177 (leg 0 seq 177) walked to -20 -440, 16.3 yd from imp 20300018 of group 47 and 2.7 yd off the Hydrospawn lane
--   800843820: group 47 woke on the walk, the priest died to a Wildspawn Imp, and step 178 found its pack dead. Seq 177 is
--   now the stand for group 47 on the spawn point of 13196 20081628 (group 46, dead by then), 23.9 yd from the nearest imp
--   and 30 yd off the lane, and seq 178 is a stand pull from it.
--   Step 222 (leg 1 seq 24), group 26, stood at -32.9 -394.9, 45.9-64 yd from its six satyrs: nothing in the tank's shot,
--   the row fell back to a plain pull and the tank fought inside the stealth camp (priest and warrior dead). The stand goes
--   back to -55 -397.04, 23.9 yd from the nearest satyr 20081661; the Shadowstalker whose lane ends there is the seq 22 row's,
--   and the clearance 60 of seq 24 holds the shot while it lives.
-- Rows: 379 steps, 94 pull groups, 304 unit rows; four step rows updated, nothing added or dropped.
-- Idempotent: keyed by (plan, leg, seq, kind, the old point); never edit this file once applied; add a newer migration.
-- dire_maul_east: map 429, 4 legs, 379 steps, 94 pull groups, 304 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -36.070, `y` = -466.930, `z` = -58.440,
`comment` = 'pull stand for group 47: the spawn point of 13196 20081628 (group 46, dead by then), 23.9 yd from the nearest imp, 30 yd off the Hydrospawn lane 800843820 (dme-r6b2-0316)'
WHERE `plan` = 'dire_maul_east' AND `leg` = 0 AND `seq` = 177 AND `kind` = 'move' AND ABS(`x` - (-20.0)) < 0.01 AND ABS(`y` - (-440.0)) < 0.01;
UPDATE `ai_dungeon_step` SET `flags` = 8192,
`comment` = 'pull group 47; stand pull from the seq 177 stand (the walk to the old approach point -20 -440 woke it, dme-r6b2-0316)'
WHERE `plan` = 'dire_maul_east' AND `leg` = 0 AND `seq` = 178 AND `kind` = 'pull' AND ABS(`x` - (-8.51)) < 0.01 AND ABS(`y` - (-456.91)) < 0.01;
UPDATE `ai_dungeon_step` SET `x` = -55.000, `y` = -397.040, `z` = -57.520,
`comment` = 'pull stand for group 26: 23.9 yd from its nearest satyr 20081661, in the tank''s shot (from -32.9 -394.9 the camp stood 46-64 yd off and the row fell back to a plain pull, dme-r6b2-0316)'
WHERE `plan` = 'dire_maul_east' AND `leg` = 1 AND `seq` = 23 AND `kind` = 'move' AND ABS(`x` - (-32.904)) < 0.01 AND ABS(`y` - (-394.947)) < 0.01;
UPDATE `ai_dungeon_step` SET
`comment` = 'pull group 26; live 4290266/4290273; stand pull from -55 -397.04 (23.9 yd from 20081661) with clearance 60: a Shadowstalker 11456 the seq 22 row missed is held off (dme-r6b2-0316)'
WHERE `plan` = 'dire_maul_east' AND `leg` = 1 AND `seq` = 24 AND `kind` = 'pull' AND ABS(`x` - (-87.6)) < 0.01 AND ABS(`y` - (-395.5)) < 0.01;
COMMIT;
