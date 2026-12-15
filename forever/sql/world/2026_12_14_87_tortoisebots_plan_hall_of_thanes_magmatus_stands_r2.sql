-- The Hall of Thanes (hall_of_thanes) leg 1 (magmatus), seq 14-32: the first live run hall-first2-1822 reached the end
-- (72/72, all four bosses) but lost the rogue and then the tank at global step 36 (pull group 13): its unit, the Dark Iron
-- Summoner 21400101, walks a waypoint lane whose south turn (150.6 -195.8) is 13.6 yd from Magmatus 261316. The pull went out
-- while it walked there, no line-of-sight point was found ("80 seen by a shooter"), the party fought it beside the boss,
-- Magmatus joined (rogue killed by Magmatus at 156.9 -189.5, 7.5 yd from his spot) and the tank died to the Summoner's
-- Fireballs with the healer split between two fights. The second patroller 21400102 turns 10 yd from Magmatus (174.0 -196.4),
-- and the static Summoner 21400104 stands 3.7 yd from him, so its own pull (old seq 17) pulls the boss in any run.
-- Now: the static Summoner 43000415 first; both patrollers are stand pulls (no-walk) from stands where only the north half of
-- their lanes is in the tank's 29 yd shot (21400101 from S_A, every shot point 27.7+ yd from Magmatus; 21400102 from S_B,
-- 53.6+ yd); the corridor pair (old seq 26/27) before 21400102; then a full rest and Magmatus himself is a stand pull from
-- S_MB 27.5 yd north-west of him (30.3+ yd from every other live pack), so he and his Summoner come to the party; the trash
-- around and behind him (old seq 17-24) follows after his death. Magmatus tactics: his Summoner dies first, Combust 1293228
-- and the Summoner's Fireball 20793 and Summon Fiery Assistant 1291218 are interrupted. Level stays 16 (the dungeon's top).
--
-- Idempotent: deletes leg 1 seq 14-32 (units first) and the Magmatus/Summoner tactic rows, and writes the same rows; never edit
-- this file once applied; add a newer migration.
--
-- hall_of_thanes: map 3065, 5 legs, 76 steps, 59 pull groups, 117 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'hall_of_thanes' AND `leg` = 1 AND `seq` BETWEEN 14 AND 32;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'hall_of_thanes' AND `leg` = 1 AND `seq` BETWEEN 14 AND 32;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('hall_of_thanes', 1, 14, 'pull', 0, 143.350, -150.950, 486.260, 10.000, 0, 0, 0, 0, '263438', 'pull group 14: the static Summoner 43000415 (49 yd from Magmatus) before the patroller 21400101, whose lane passes 4.6 yd from it (hall-r2)'),
('hall_of_thanes', 1, 15, 'move', 0, 123.186, -158.773, 486.746, 0.000, 0, 0, 0, 0, '', 'stand S_A for pull group 13: only the north half of 21400101''s lane is in the 29 yd shot, every shot point 27.7+ yd from Magmatus (hall-r2, hall-first2-1822)'),
('hall_of_thanes', 1, 16, 'pull', 0, 136.010, -161.790, 485.940, 10.000, 0, 0, 16785408, 0, '263438', 'pull group 13: patrolling Summoner 21400101 shot from S_A, never walked at: its south turn is 13.6 yd from Magmatus (rogue and tank died, hall-first2-1822)'),
('hall_of_thanes', 1, 17, 'pull', 0, 156.880, -166.670, 486.280, 15.400, 0, 0, 0, 0, '263470,263396,263397', 'pull group 15 (25.9+ yd from Magmatus)'),
('hall_of_thanes', 1, 18, 'pull', 0, 161.540, -108.020, 488.450, 10.000, 0, 0, 0, 0, '263396', 'pull group 25: the corridor patroller 21400081 before 21400102, its lane is 29.1 yd from S_B (hall-r2)'),
('hall_of_thanes', 1, 19, 'pull', 0, 163.250, -106.260, 488.740, 15.100, 0, 0, 0, 0, '263396,263397', 'pull group 26, before 21400102 (hall-r2)'),
('hall_of_thanes', 1, 20, 'move', 0, 143.355, -150.946, 486.257, 0.000, 0, 0, 0, 0, '', 'stand S_B (the spot of 43000415) for pull group 24: only 21400102''s north end is in the 29 yd shot, every shot point 53.6+ yd from Magmatus (hall-r2)'),
('hall_of_thanes', 1, 21, 'pull', 0, 168.270, -139.800, 485.960, 10.000, 0, 25, 16785408, 0, '263438', 'pull group 24: patrolling Summoner 21400102 shot from S_B, never walked at: its south turn is 10 yd from Magmatus (hall-r2)'),
('hall_of_thanes', 1, 22, 'rest', 0, 153.970, -170.000, 486.340, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines at S_MB before Magmatus (hall-r2)'),
('hall_of_thanes', 1, 23, 'move', 0, 153.970, -170.000, 486.340, 0.000, 0, 0, 0, 0, '', 'stand S_MB for Magmatus: 27.5 yd from him (in the 29 yd shot), 25.1 from his Summoner 21400104, 30.3+ from every other live pack (hall-r2)'),
('hall_of_thanes', 1, 24, 'boss', 261316, 164.233, -195.540, 486.291, 0.000, 0, 0, 8192, 0, '', 'boss Magmatus, shot from S_MB: he and his Summoner 21400104 (3.7 yd) come to the party, away from the Engineers around him (hall-r2)'),
('hall_of_thanes', 1, 25, 'pull', 0, 165.870, -192.090, 486.290, 10.000, 0, 0, 0, 0, '263438', 'pull group 16: Summoner 21400104 beside Magmatus comes in his fight; this row clears a survivor (hall-r2)'),
('hall_of_thanes', 1, 26, 'pull', 0, 188.450, -202.140, 486.560, 13.000, 0, 0, 0, 0, '263397', 'pull group 17, after Magmatus (hall-r2)'),
('hall_of_thanes', 1, 27, 'pull', 0, 171.380, -219.660, 486.260, 10.000, 0, 0, 0, 0, '263397', 'pull group 18, after Magmatus (hall-r2)'),
('hall_of_thanes', 1, 28, 'pull', 0, 141.080, -197.440, 486.710, 10.000, 0, 0, 0, 0, '263397', 'pull group 19, after Magmatus (hall-r2)'),
('hall_of_thanes', 1, 29, 'pull', 0, 191.450, -177.490, 486.260, 10.000, 0, 0, 0, 0, '263470', 'pull group 20, after Magmatus (hall-r2)'),
('hall_of_thanes', 1, 30, 'pull', 0, 195.710, -174.600, 486.580, 10.000, 0, 0, 0, 0, '263470', 'pull group 21, after Magmatus (hall-r2)'),
('hall_of_thanes', 1, 31, 'pull', 0, 202.960, -182.360, 486.480, 10.000, 0, 0, 0, 0, '263470', 'pull group 22, after Magmatus (hall-r2)'),
('hall_of_thanes', 1, 32, 'pull', 0, 184.870, -155.340, 486.350, 10.000, 0, 0, 0, 0, '263438', 'pull group 23, after Magmatus (hall-r2)');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('hall_of_thanes', 1, 14, 0, 263438, 143.355, -150.946, 486.257, 'pack', ''),
('hall_of_thanes', 1, 16, 0, 263438, 136.008, -161.794, 485.939, 'pack', ''),
('hall_of_thanes', 1, 17, 0, 263470, 157.843, -162.644, 486.230, 'pack', ''),
('hall_of_thanes', 1, 17, 1, 263396, 158.033, -164.908, 486.247, 'pack', ''),
('hall_of_thanes', 1, 17, 2, 263397, 157.073, -167.658, 486.284, 'pack', ''),
('hall_of_thanes', 1, 17, 3, 263470, 154.554, -171.484, 486.347, 'pack', ''),
('hall_of_thanes', 1, 18, 0, 263396, 161.540, -108.021, 488.446, 'pack', ''),
('hall_of_thanes', 1, 19, 0, 263396, 162.851, -111.323, 488.540, 'pack', ''),
('hall_of_thanes', 1, 19, 1, 263397, 163.649, -101.198, 488.937, 'pack', ''),
('hall_of_thanes', 1, 21, 0, 263438, 168.266, -139.799, 485.964, 'pack', ''),
('hall_of_thanes', 1, 21, 1, 263438, 172.481, -143.710, 485.587, 'patrol', ''),
('hall_of_thanes', 1, 24, 0, 261316, 164.233, -195.540, 486.291, 'boss', ''),
('hall_of_thanes', 1, 25, 0, 263438, 165.873, -192.092, 486.286, 'pack', ''),
('hall_of_thanes', 1, 26, 0, 263397, 186.799, -204.646, 486.467, 'pack', ''),
('hall_of_thanes', 1, 26, 1, 263397, 190.096, -199.641, 486.651, 'pack', ''),
('hall_of_thanes', 1, 27, 0, 263397, 171.380, -219.658, 486.257, 'pack', ''),
('hall_of_thanes', 1, 28, 0, 263397, 141.080, -197.444, 486.708, 'pack', ''),
('hall_of_thanes', 1, 29, 0, 263470, 191.452, -177.493, 486.257, 'pack', ''),
('hall_of_thanes', 1, 30, 0, 263470, 195.709, -174.603, 486.577, 'pack', ''),
('hall_of_thanes', 1, 30, 1, 263470, 196.305, -174.715, 486.610, 'patrol', ''),
('hall_of_thanes', 1, 31, 0, 263470, 202.960, -182.356, 486.478, 'pack', ''),
('hall_of_thanes', 1, 32, 0, 263438, 184.872, -155.344, 486.353, 'pack', '');

DELETE FROM `ai_boss_tactic` WHERE `map` = 3065 AND (
    (`boss_entry` = 261316 AND `kind` IN ('kill_first', 'interrupt')) OR (`boss_entry` = 263438 AND `kind` = 'interrupt'));
INSERT INTO `ai_boss_tactic`
(`map`, `boss_entry`, `kind`, `target_entry`, `spell_id`, `priority`, `param`, `comment`) VALUES
(3065, 261316, 'kill_first', 263438, 0, 1, 0, 'Magmatus: his Dark Iron Summoner 21400104 first (Fireball 20793 again and again, a Fiery Assistant every 30-35 s); it killed the tank in hall-first2-1822'),
(3065, 261316, 'interrupt', 0, 1293228, 0, 0, 'Magmatus Combust 1293228: 3 s cast on a random player'),
(3065, 263438, 'interrupt', 0, 1291218, 0, 0, 'Dark Iron Summoner Summon Fiery Assistant 1291218: 4 s cast'),
(3065, 263438, 'interrupt', 0, 20793, 0, 0, 'Dark Iron Summoner Fireball 20793: 3 s cast, cast again and again');
COMMIT;
