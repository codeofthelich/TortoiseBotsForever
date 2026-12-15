-- Dire Maul West (dire_maul_west), leg 0: land the group 29 rest and stand and the seven Spectre lane points on the server.
-- The two migrations that move them (2026_12_11_75 and 2026_12_11_81) key their UPDATEs on a bare float equality over
-- `ai_dungeon_step`.`x`/`y`/`z`, and those columns are FLOAT: MySQL compares a FLOAT column with a decimal literal in double
-- precision, so `x = 105.905` never matches the stored value (MySQL 8.0.46 on the plan server: `SELECT CAST(105.905 AS FLOAT)
-- = 105.905` is 0, and the same for 84.985 and -80.695). Both files therefore matched no row on the server, while the plan test
-- and plan_clearance replay their SET clauses and validate rows the server never loaded.
-- Live runs dmw-r10a-2138 and dmw-r11a-0109 (level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1) show the old points in use:
-- the group 29 stand pull opened with the tank at 85.0 449.8, the point 2026_12_11_75 replaces (r11 lost 13 members to the four
-- ghosts, the wipe the new stand avoids), and the row 127 status read "the pack's point is 66.3 yd off" with the tank at the camp
-- 100.0 538.9, the distance to the old point 36.120 556.748 (the new point is 18.0 yd from the camp).
-- The SET clauses below are the ones 2026_12_11_75 and 2026_12_11_81 write, character for character; only the keys differ: an
-- integer `seq` and a `kind` string compare exactly, so the row is found, and the absolute values make the UPDATE idempotent.
-- No unit row, radius, param, flag, entry or other row changes; the counts stay the same.
-- Idempotent: absolute values keyed by (plan, leg, seq, kind); never edit this file once applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 519 steps, 97 pull groups, 280 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 72.000, `y` = 450.000, `comment` = 'rest to the full lines before pull group 29: 32.7 yd from the nearest Eldreth ghost (at 79.6 451.4 a wandering Spirit 11472 killed the resting priest, dmw-r9a-1942)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 102 AND `kind` = 'rest';
UPDATE `ai_dungeon_step` SET `x` = 87.000, `y` = 441.000, `comment` = 'pull group 29 stand: only Spirit 20300088 in shot (27.9 yd); the other ghosts 32.7 yd or more, group 28 32.1 yd or more (from 84.985 449.762 the stand pull drew all four, dmw-r9a-1942)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 103 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = 104.764, `y` = 533.630, `z` = 28.602, `comment` = 'Eldreth Spectre 20300150 (inner lane 803001500), stand pull from the camp; centred where its lane passes the camp, 7.1 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 112 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = 105.539, `y` = 531.377, `z` = 28.601, `comment` = 'Eldreth Spectre 20300151 (inner lane 803001510), stand pull from the camp; centred where its lane passes the camp, 9.4 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 115 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = 103.938, `y` = 530.885, `z` = 28.601, `comment` = 'Eldreth Spectre 20300152 (inner lane 803001520), stand pull from the camp; centred where its lane passes the camp, 9.0 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 117 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = 118.556, `y` = 537.663, `z` = 28.601, `comment` = 'Eldreth Spectre 20300149 (outer lane 803001490), stand pull from the camp; centred where its lane passes the camp, 18.6 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 120 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = 118.131, `y` = 537.016, `z` = 28.601, `comment` = 'Eldreth Spectre 20084320 (outer lane 800843200), stand pull from the camp; centred where its lane passes the camp, 18.2 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 122 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = 118.772, `y` = 540.197, `z` = 28.605, `comment` = 'Eldreth Spectre 20084322 (outer lane 800843220), stand pull from the camp; centred where its lane passes the camp, 18.8 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 125 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = 118.035, `y` = 538.464, `z` = 28.601, `comment` = 'Eldreth Spectre 20084311 (outer lane 800843110), stand pull from the camp; centred where its lane passes the camp, 18.0 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 127 AND `kind` = 'pull';
COMMIT;
