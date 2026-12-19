-- dire_maul_north: map 429, 5 legs, 187 steps, 73 pull groups, 238 unit rows
--
-- The live segment dmn-joins1-0040 (level 58, live/dmn-joins, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=1, global
-- 71-103) and dmn-g2le-1510 (level 60, live/dmn-kromboss) both wiped at global 94 = (1,27), the stand pull of the two edge
-- Brutes 20201615/20201617 from the ramp top R 393.6 315.467 11.238. The first Brute died alone (joins1, 19 s); on the
-- second the Brute 20134821 formation and a Mage-Lord joined (g2le: "the tank picks up 11444 off the healer"), the Mage-Lord's
-- casts started the line-of-sight pull, the tank went out onto the ledge and died at 381.8 292.4, 7.4 yd from the two ring
-- laps 802016190/802016210, whose Brutes joined too: four Brutes and a Mage-Lord, full wipe. R is 19.1/18.9 yd from the edge
-- laps but only 17.5 yd (flat) from the formation lap 801348210 (nodes 381 298 -> 421 298), inside a level 57-58 Brute's
-- 17-19 yd wake. The edge Brutes are now shot from the ramp stand T 393.333 320.0 9.905 (22.0 yd from the formation lap,
-- 23.6/23.4 from the edge laps, 36.1/36.2 from the ring laps), the stand the formation's own pull (1,31) already uses; the
-- pull point is the T-era point straight north of T (row (1,35)). The two Brutes stay one row: their laps are mirrored and
-- meet on the y 297 edge, so a one-Brute row is held by the other (dmn-full2-1009). Only (1,25)-(1,27) change; the
-- unit rows of (1,27) are written again unchanged.
--
-- Idempotent: deletes leg 1 seq 25-27 (units first) and writes the same rows; never edit this file once applied; add a newer
-- migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` BETWEEN 25 AND 27;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` BETWEEN 25 AND 27;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 25, 'rest', 0, 393.3, 324.0, 8.17, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at S2b before the two edge Brutes 20201615/20201617, shot from T since dmn-joins1-0040 (R is 17.5 yd from the formation lap)', 0),
('dire_maul_north', 1, 26, 'move', 0, 393.333, 320.0, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand T for the edge Brutes: 23.6/23.4 yd from their laps, 22.0 from the formation lap 801348210, 36.1 from the ring laps (dmn-joins1-0040)', 0),
('dire_maul_north', 1, 27, 'pull', 0, 393.602, 296.909, 11.203, 5, 0, 30, 83894272, 0, '11441', 'the two edge Brutes 20201615 (lane 802016150) and 20201617 (lane 802016170), mirrored laps: one stand pull from T (seq 26), fight back at S2b, before the formation (dmn-joins1-0040)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 27, 0, 11441, 332.414, 296.704, 11.204, 'pack', ''),
('dire_maul_north', 1, 27, 1, 11441, 436.962, 297.392, 11.203, 'pack', '');
COMMIT;
