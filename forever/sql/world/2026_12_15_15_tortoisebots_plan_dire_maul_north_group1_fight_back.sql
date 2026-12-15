-- dire_maul_north: map 429, 5 legs, 187 steps, 73 pull groups, 239 unit rows
--
-- dmn-r3a-0926 and dmn-r3b-0930 (level 58, live/dmn-r3, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=0 InterruptOrder=1
-- AuraTactics=1, global 71-103, global step = 67 + leg 1 seq) both lost members at global 76 = (1,9), pull group 1 (Brute
-- 20134819 + Mage-Lord 20134862): r3a 8 deaths + 1 wipe + a back-off pause, r3b 4 deaths, the tank died in both. The row was
-- a plain pull: the party fought on the pack and stood 10-13 yd from group 2 (Brute 20134817 484.8 192.5, Mage-Lord 20134870
-- 471.8 192.9; the Mage-Lord 20134862 itself is 12.9 yd from that Brute), and group 2's Brute joined (r3a hold fight-units
-- 11441/11444/11441; deaths at 461.7 184.3, 471.2 182.3, 491.5 184.2). Group 1 is now a stand pull with fight back: shot
-- from the approach point (1,8) 460.8 156.0 (Brute 25.1 yd, Mage-Lord 35.5, group 2 38.5/43.7) and fought at (1,7)
-- 458.133 152.8 (group 2 42.3/47.8), which becomes a full rest so the party heals after group 0 first. (1,10) stays a plain
-- pull of group 2 alone.
-- r3b's global 94 wipe came after a stalled edge-Brute stand pull was resumed: the resume pulls as a plain pull, the tank
-- walked onto the ledge (death 382.7 302.0, 3.8 yd from the formation lap 801348210) and the formation's Brute and a Mage-Lord
-- joined. The live brief now skips such a pause instead; (1,35) then pulls whichever edge Brute is left (both spawns, a dead
-- one is passed) from T after the formation, where before it named 20201617 only.
--
-- Idempotent: deletes leg 1 seq 7-9 and 35 (units first) and writes them again; never edit this file once applied; add a
-- newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND (`seq` BETWEEN 7 AND 9 OR `seq` = 35);
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND (`seq` BETWEEN 7 AND 9 OR `seq` = 35);
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 7, 'rest', 0, 458.133, 152.8, 4.038, 0, 0, 0, 1048576, 0, '', 'rest to the full lines after group 0; the fight point of pull group 1 (seq 9), 42.3/47.8 yd from group 2 (Mage-Lord 20134870 / Brute 20134817) (dmn-r3a/b)', 0),
('dire_maul_north', 1, 8, 'move', 0, 460.8, 156.0, 4.038, 0, 0, 0, 0, 0, '', 'stand for pull group 1: Brute 20134819 25.1 yd, Mage-Lord 20134862 35.5, group 2 38.5/43.7 yd (dmn-r3a/b)', 0),
('dire_maul_north', 1, 9, 'pull', 0, 483.84, 175.7, 2.94, 6.31, 0, 30, 83894272, 0, '11441,11444', 'pull group 1 (Brute 20134819, Mage-Lord 20134862): stand pull from seq 8, fight back at seq 7; the plain pull fought 10-13 yd from group 2 and drew its Brute (dmn-r3a/b)', 0),
('dire_maul_north', 1, 35, 'pull', 0, 393.602, 296.909, 11.203, 5, 0, 30, 83894272, 0, '11441', 'the edge Brute left by seq 27 (20201617 or 20201615, mirrored laps 802016170/802016150): stand pull from T (seq 34), fight back at S2b, after the formation; a dead one is passed (dmn-r3b)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_north', 1, 9, 0, 11441, 480.492, 171.572, 2.936, 'pack', ''),
('dire_maul_north', 1, 9, 1, 11444, 487.189, 179.82, 2.936, 'pack', ''),
('dire_maul_north', 1, 35, 0, 11441, 436.962, 297.392, 11.203, 'pack', ''),
('dire_maul_north', 1, 35, 1, 11441, 332.414, 296.704, 11.204, 'pack', '');
COMMIT;
