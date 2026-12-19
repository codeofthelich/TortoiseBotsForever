-- dire_maul_north: map 429, 5 legs, 187 steps, 73 pull groups, 238 unit rows
--
-- The live segment dmn-g1le-1332 (level 60, live/dmn-kromboss + 2026_12_14_79 as a live edit, AutoCc=0 StandPullPreCc=0
-- StallGuards=1 LosPull=1, global 71-103) proved Guard Fengus from stand F (0 deaths 82-91), but global 94 = (1,27), the Brute
-- 20134821 with the two Mage-Lords 20134841/20134842 of its creature formation, still killed the party: 8 member deaths (healer,
-- tank, hunter, rogue by the Mage-Lords, mage by a Brute), one back-off pause, one help. At +61 s a second Brute (another guid
-- than the pulled one) joined, the hunter and the tank turned to it; the run had waited at 13:17:48 for "11441 of another
-- patrol, 18.2 yd from the pull's way" right before that pull, and the tank fought out to 401-409 298-309 on the ledge, 7-9 yd
-- from the lanes 802016150 / 802016170 of the two edge Brutes 20201615 / 20201617, which were still alive (their row (1,31) came
-- after). dmn-full2-1009 lost the same pull the same way (Brutes ...286/...288 killed the healer and the hunter on the ledge).
-- The two edge Brutes are now pulled first, from the ramp top R, and the formation after them, from T; each pull keeps its
-- fight back at the S2b rest right before its stand. Rows are swapped by seq: (1,26)/(1,27) take the old (1,30)/(1,31) rows and
-- (1,30)/(1,31) the old (1,26)/(1,27) rows (stand and fight point re-pointed in the comments); (1,25) and (1,29) get new
-- comments; (1,28) is written unchanged. Nothing else changes.
--
-- Idempotent: deletes leg 1 seq 25-31 (units first) and writes the same rows; never edit this file once applied; add a newer
-- migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` BETWEEN 25 AND 31;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` BETWEEN 25 AND 31;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 25, 'rest', 0, 393.3, 324.0, 8.17, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at S2b before the two edge Brutes 20201615/20201617, pulled before the formation since dmn-g1le-1332; 25.8+ yd from every live edge lap', 0),
('dire_maul_north', 1, 26, 'move', 0, 393.6, 315.467, 11.238, 0, 0, 0, 0, 0, '', 'ramp top stand R for the edge Brutes 20201615/20201617: ledge level, sight of the y 296 edge, 19.2/18.6 yd from their lanes (dmn-full2-1009)', 0),
('dire_maul_north', 1, 27, 'pull', 0, 393.103, 296.272, 11.203, 5, 0, 30, 83894272, 0, '11441', 'the two edge Brutes 20201615 (lane 802016150) and 20201617 (lane 802016170): one stand pull from seq 26, fight back at S2b; before the formation, whose fight they joined (dmn-g1le-1332)', 0),
('dire_maul_north', 1, 28, 'move', 0, 393.3, 324.0, 8.17, 0, 0, 0, 0, 0, '', 'back down to S2b for the rest (T is 21.9-23.8 yd from three live edge laps)', 0),
('dire_maul_north', 1, 29, 'rest', 0, 393.3, 324.0, 8.17, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at S2b before the Brute 20134821 and its two Mage-Lords (both edge Brutes dead, dmn-g1le-1332)', 0),
('dire_maul_north', 1, 30, 'move', 0, 393.333, 320.0, 9.905, 0, 0, 0, 0, 0, '', 'ramp stand T for the Brute 20134821 formation: 21.8 yd from its lane 801348210, in sight of the y 296-298 edge (dmn-r13a-0713)', 0),
('dire_maul_north', 1, 31, 'pull', 0, 393.205, 298.152, 11.209, 5, 0, 30, 83894272, 0, '11441,11444', 'ledge-edge Brute 20134821 (lane 801348210) and the Mage-Lords 20134841/20134842 of its formation: stand pull from seq 30, fight back at S2b, after the edge Brutes (dmn-g1le-1332)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 27, 0, 11441, 332.414, 296.704, 11.204, 'pack', ''),
('dire_maul_north', 1, 27, 1, 11441, 436.962, 297.392, 11.203, 'pack', ''),
('dire_maul_north', 1, 31, 0, 11441, 420.708, 212.934, 11.215, 'pack', ''),
('dire_maul_north', 1, 31, 1, 11444, 413.308, 200.467, 11.298, 'pack', ''),
('dire_maul_north', 1, 31, 2, 11444, 425.703, 203.455, 11.29, 'pack', '');
COMMIT;
