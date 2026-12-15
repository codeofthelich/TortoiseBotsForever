-- dire_maul_north: map 429, 5 legs, 190 steps, 74 pull groups, 239 unit rows
--
-- dmn-r7 (2026-12-15): the y 296-298 ledge edge in one order, every edge fight at the ramp foot. Rounds r3-r6 failed in global
-- 94-106 at a different spot in every copy (dmn-r5a wipe at 101 on the ledge top, dmn-r5b wipe at 97 with Gordok Mastiffs and a
-- 600 s "formation never in sight" pause at 101, dmn-r6a a ring-lap Brute in the 101 fight at 389.3 290.0 and a stalled round,
-- dmn-r6b a setup-displaced Guard Fengus at 85). Two causes are timing, not position:
--   1. Three patrols share the edge: the Brute 20134821 formation (lane 801348210, 21.8 yd from T) and the mirrored edge Brutes
--      20201615 / 20201617 (lanes 802016150 / 802016170, 23.7 / 23.1 yd from T). Old seq 30 pulled the pair, old seq 34 the
--      formation, old seq 38 the pair's survivor. A survivor still on its lap at the formation's pull is a second patrol
--      within the row's 30 yd clearance of T: the gate holds the shot (OtherPatrolHold) and whichever patrol passes the lip
--      first is the one that comes. Now both mirrored Brutes die first (seq 31, then seq 34 for a survivor; a dead one is
--      passed) and the formation is the last patrol on the edge (seq 37): at its shot no other living patrol is within 30 yd
--      of T (ring laps 802016190 / 802016210 35.7 yd, group 8 45.6 yd; 801348350, Fengus 800843790 and the ramp Mage-Lord
--      802016980 are dead by seq 27 / 18 / 22).
--   2. Fights that settle on the ledge top meet the ring laps (31.2 yd from the lip, 6 yd from the dmn-r6a fight spot) and
--      group 8 (Brute 20134797 + Mastiffs 20198299-20198307 on the turning corners of three edge laps, 1.1 / 4.4 / 5.1 yd).
--      Every edge stand pull (seq 31, 34, 37) now fights back at the ramp foot 393.067 336.0 2.971 (out of sight of the edge,
--      31.1+ yd from every edge lap, 51.6+ from the ring laps, 54.2 from group 8), with a full rest there before each shot.
-- Leg 1 seq 28-39 are written again in place (12 rows for 12 rows, nothing renumbered): 28 move foot, 29 rest foot (fight point
-- of 31), 30 T, 31 pull the pair, 32 rest foot (of 34), 33 T, 34 pull the survivor, 35 rest foot (of 37), 36 T, 37 pull the
-- formation, 38 rest foot, 39 move T (the walk on to group 8). The unit rows of old seq 30 / 34 / 38 move to 31 / 37 / 34 with
-- their values; seq 27 and every row from seq 40 are unchanged.
--
-- Idempotent: leg 1 step rows seq 28-39 and unit rows seq 28-39 are deleted and written again with literal values; never edit
-- this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` IN (28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39);
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` IN (28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39);
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 28, 'move', 0, 393.067, 336.0, 2.971, 0, 0, 0, 0, 0, '', 'down to the ramp foot after the Brute 20134835: every edge fight is fought here, out of sight of the y 296-298 edge, 37.8+ yd from the live edge laps (dmn-r7)', 0),
('dire_maul_north', 1, 29, 'rest', 0, 393.067, 336.0, 2.971, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at the ramp foot; the fight point of seq 31 (dmn-r7)', 0),
('dire_maul_north', 1, 30, 'move', 0, 393.333, 320.0, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand T for the mirrored edge Brutes: 23.7/23.1 yd from their laps (dmn-joins1-0040)', 0),
('dire_maul_north', 1, 31, 'pull', 0, 393.602, 296.909, 11.203, 5, 0, 30, 83894272, 0, '11441', 'the mirrored edge Brutes 20201615 (lane 802016150) and 20201617 (lane 802016170): stand pull from T (seq 30), fight back at the ramp foot (seq 29), before the formation (dmn-r7)', 0),
('dire_maul_north', 1, 32, 'rest', 0, 393.067, 336.0, 2.971, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at the ramp foot; the fight point of seq 34 (dmn-r7)', 0),
('dire_maul_north', 1, 33, 'move', 0, 393.333, 320.0, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand T for the mirrored Brute left by seq 31 (dmn-r7)', 0),
('dire_maul_north', 1, 34, 'pull', 0, 393.602, 296.909, 11.203, 5, 0, 30, 83894272, 0, '11441', 'the mirrored edge Brute left by seq 31 (20201617 or 20201615): stand pull from T (seq 33), fight back at the ramp foot (seq 32), before the formation; a dead one is passed (dmn-r7)', 0),
('dire_maul_north', 1, 35, 'rest', 0, 393.067, 336.0, 2.971, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at the ramp foot before the Brute 20134821 and its two Mage-Lords; the fight point of seq 37 (dmn-r7)', 0),
('dire_maul_north', 1, 36, 'move', 0, 393.333, 320.0, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand T for the Brute 20134821 formation: 21.8 yd from its lane 801348210, the last live patrol within 30 yd (dmn-r7)', 0),
('dire_maul_north', 1, 37, 'pull', 0, 393.205, 298.152, 11.209, 5, 0, 30, 83894272, 0, '11441,11444', 'ledge-edge Brute 20134821 (lane 801348210) and the Mage-Lords 20134841/20134842 of its formation, the last edge patrol: stand pull from T (seq 36), fight back at the ramp foot (seq 35) (dmn-r7)', 0),
('dire_maul_north', 1, 38, 'rest', 0, 393.067, 336.0, 2.971, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at the ramp foot before group 8 (all six ledge-edge patrollers dead) (dmn-r7)', 0),
('dire_maul_north', 1, 39, 'move', 0, 393.333, 320.0, 9.905, 0, 0, 0, 0, 0, '', 'up the ramp to T on the way to the group 8 stand (dmn-r7)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 31, 0, 11441, 332.414, 296.704, 11.204, 'pack', ''),
('dire_maul_north', 1, 31, 1, 11441, 436.962, 297.392, 11.203, 'pack', ''),
('dire_maul_north', 1, 34, 0, 11441, 436.962, 297.392, 11.203, 'pack', ''),
('dire_maul_north', 1, 34, 1, 11441, 332.414, 296.704, 11.204, 'pack', ''),
('dire_maul_north', 1, 37, 0, 11441, 420.708, 212.934, 11.215, 'pack', ''),
('dire_maul_north', 1, 37, 1, 11444, 413.308, 200.467, 11.298, 'pack', ''),
('dire_maul_north', 1, 37, 2, 11444, 425.703, 203.455, 11.29, 'pack', '');
COMMIT;
