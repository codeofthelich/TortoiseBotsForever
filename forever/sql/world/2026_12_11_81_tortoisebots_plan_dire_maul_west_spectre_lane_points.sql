-- Dire Maul West (dire_maul_west), leg 0, upper hall: each gallery Spectre's stand pull is centred where its lane passes the
-- camp (dmw-r10a-2138, 2026-12-11, level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1).
-- Round 9's eight sweep pulls (seq 110, 112, 115, 117, 120, 122, 125, 127) stood on the Spectres' own spawns, 66-229 yd from
-- the camp C = 100.0 538.9 29.2. In 75 min at the camp no Spectre died: seven rows paused after 559-656 s ("patrol pull: the
-- pack's formation 0x.. is alive but did not come within sight of the stand in 600 s"), and the status notes read each Spectre
-- only while it walked near its own spawn ("waiting ... for 11473 0x2c to come within 28.5 yd (now 115.3 / 95.8 / 76.4 yd, out
-- of sight)") before it dropped out of the read on its way to the camp. The run code lists a stand-pull row's patroller only
-- within the row's radius + kStandPullSeeYd (60) of the row's point (runtime/DungeonRunPolicy.h ClassifyPullRead), and the spawns
-- are 66-229 yd from the camp, so a Spectre is never a patroller while it is in the camp's shot. No Spectre engaged the resting
-- party either, so "the others walk in and die" did not happen.
-- Each of the seven points moves onto its own lane where the lane passes the camp, 7.1-18.8 yd off C (inner lanes 7.1 / 9.4 /
-- 9.0 yd, outer 18.6 / 18.2 / 18.8 / 18.0 yd), 31.1-33.7 yd from the nearest living pack (11477 20300129) and 25.4 yd on the
-- straight camp -> point walk, so the row reads its Spectre as it passes the camp. The outer points are not their lanes'
-- nearest nodes (those sit 8.0-8.8 yd from 11477 20300129): they are points on the lanes' east-gallery segments.
-- Seq 110 stays (its lane 800843140 already passes 9.0 yd from the camp), and every other step row and every unit row stay as
-- they are: a unit row keeps the Spectre's spawn, so the host still binds each row's own Spectre by spawn id. The counts hold.
-- Idempotent: the seven UPDATEs are keyed by (plan, leg, seq, kind, the old point), so a second run matches no row. Never edit
-- this file once applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 519 steps, 97 pull groups, 280 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 104.764, `y` = 533.630, `z` = 28.602, `comment` = 'Eldreth Spectre 20300150 (inner lane 803001500), stand pull from the camp; centred where its lane passes the camp, 7.1 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 112 AND `kind` = 'pull' AND `x` = 105.905 AND `y` = 400.449 AND `z` = 28.601;
UPDATE `ai_dungeon_step` SET `x` = 105.539, `y` = 531.377, `z` = 28.601, `comment` = 'Eldreth Spectre 20300151 (inner lane 803001510), stand pull from the camp; centred where its lane passes the camp, 9.4 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 115 AND `kind` = 'pull' AND `x` = -80.695 AND `y` = 400.128 AND `z` = 28.601;
UPDATE `ai_dungeon_step` SET `x` = 103.938, `y` = 530.885, `z` = 28.601, `comment` = 'Eldreth Spectre 20300152 (inner lane 803001520), stand pull from the camp; centred where its lane passes the camp, 9.0 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 117 AND `kind` = 'pull' AND `x` = -76.115 AND `y` = 536.420 AND `z` = 28.602;
UPDATE `ai_dungeon_step` SET `x` = 118.556, `y` = 537.663, `z` = 28.601, `comment` = 'Eldreth Spectre 20300149 (outer lane 803001490), stand pull from the camp; centred where its lane passes the camp, 18.6 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 120 AND `kind` = 'pull' AND `x` = 119.786 AND `y` = 407.491 AND `z` = 28.601;
UPDATE `ai_dungeon_step` SET `x` = 118.131, `y` = 537.016, `z` = 28.601, `comment` = 'Eldreth Spectre 20084320 (outer lane 800843200), stand pull from the camp; centred where its lane passes the camp, 18.2 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 122 AND `kind` = 'pull' AND `x` = -72.377 AND `y` = 388.903 AND `z` = 27.989;
UPDATE `ai_dungeon_step` SET `x` = 118.772, `y` = 540.197, `z` = 28.605, `comment` = 'Eldreth Spectre 20084322 (outer lane 800843220), stand pull from the camp; centred where its lane passes the camp, 18.8 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 125 AND `kind` = 'pull' AND `x` = -88.402 AND `y` = 556.496 AND `z` = 28.603;
UPDATE `ai_dungeon_step` SET `x` = 118.035, `y` = 538.464, `z` = 28.601, `comment` = 'Eldreth Spectre 20084311 (outer lane 800843110), stand pull from the camp; centred where its lane passes the camp, 18.0 yd off (at its spawn the row never read it near the camp: 7 pauses, dmw-r10a-2138)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 127 AND `kind` = 'pull' AND `x` = 36.120 AND `y` = 556.748 AND `z` = 28.605;
COMMIT;
