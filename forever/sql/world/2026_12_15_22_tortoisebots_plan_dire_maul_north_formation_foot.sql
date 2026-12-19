-- dire_maul_north: map 429, 5 legs, 190 steps, 74 pull groups, 239 unit rows
--
-- dmn-r5a-1204 (2026-12-15, forever-test3, level 58, live/dmn-r3 4269c668e + live edits dmn-r3/dmn-r4/dmn-r5, AutoCc=0
-- StandPullPreCc=0 StallGuards=1 LosPull=0 InterruptOrder=1 AuraTactics=1) ran global 71-100 clean and wiped at global 101 =
-- (1,34), the stand pull of the Brute 20134821 formation (lane 801348210) with its two Mage-Lords 20134841/20134842 (they
-- joined, "joiners 2 (entry 11444 x2)"). The pull opened with the tank at 397.4 315.5 on the ledge top; the fight point was
-- S2b 393.3 324.0 8.17 (seq 32), 8.5 yd below the ramp lip and 25.8 yd from the formation lap. The tank used Shield Wall and
-- Last Stand and died 35 s in to a Mage-Lord at 404.8 308.9, back on the ledge top among the casters; a Brute then killed the
-- other four (Garog at 398.5 280.2, on the ring lap 802016210). The same row ran at party min 10 % (dmn-r3a) and with two
-- deaths (dmn-r4a): one fight of three elites 8.5 yd under the casters' ledge is the edge of what the party survives.
--
-- The fix moves only the formation's fight point (kPlanFlagStandPullFightBack fights at the row right before the stand) from
-- S2b down to the ramp foot 393.067 336.0 2.971 (the plan's own approach point, seq 25, on the mesh): 20.5 yd below the lip,
-- out of sight of the y 296-298 edge the Mage-Lords cast from (the lip cuts the line), 37.8 yd from the formation lap
-- 801348210 (S2b 25.8), 39.1 / 39.7 yd from the edge laps 802016170 / 802016150 (S2b 27.1 / 27.7) and 51.6+ yd from the ring
-- laps 802016190 / 802016210 (S2b 39.7). The Brute follows the tank down the ramp and the Mage-Lords must come to the lip or
-- down the ramp to see the party, away from the ring and edge laps. Seq 31 (the walk down) and seq 32 (the full rest, which is
-- the fight point) stand there; seq 33 (T) and seq 34 (the shot) keep every value but seq 34's comment. No row is added or
-- removed, no unit row changes, nothing is renumbered.
--
-- Idempotent: leg 1 step rows seq 31, 32 and 34 are deleted and written again with literal values (their unit rows stay);
-- never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` IN (31, 32, 34);
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 31, 'move', 0, 393.067, 336.0, 2.971, 0, 0, 0, 0, 0, '', 'down to the ramp foot for the rest before the Brute 20134821 formation: 37.8 yd from its lap 801348210, 39.1+ from the edge laps, out of sight of the y 296-298 edge (dmn-r5a)', 0),
('dire_maul_north', 1, 32, 'rest', 0, 393.067, 336.0, 2.971, 0, 0, 0, 1048576, 0, '', 'rest to the full lines at the ramp foot before the Brute 20134821 and its two Mage-Lords; the fight point of seq 34, 20.5 yd below the lip (dmn-r5a)', 0),
('dire_maul_north', 1, 34, 'pull', 0, 393.205, 298.152, 11.209, 5, 0, 30, 83894272, 0, '11441,11444', 'ledge-edge Brute 20134821 (lane 801348210) and the Mage-Lords 20134841/20134842 of its formation: stand pull from seq 33, fight back at the ramp foot (seq 32), after the edge Brutes (dmn-r5a)', 0);
COMMIT;
