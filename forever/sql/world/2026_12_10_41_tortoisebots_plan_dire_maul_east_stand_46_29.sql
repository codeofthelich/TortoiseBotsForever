-- Dire Maul East, the dme-full3-0956 run of 2026-12-10 (level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1): two
--   wipes, both from a plain pull whose melee walk stepped into the next pack.
-- Step 172 was a plain pull of group 46 (13196 -36.07 -466.93, 13197 -26.03 -467.01) from where group 45 died: the
--   tank and the melee went in to -56..-40 -454, group 47 (11457 + five 13276, its nearest unit 15.0 yd from group
--   46's 13197) joined, and five died. Group 46 is a stand pull now from a new move -60 -455, 46.3 yd from group 47.
-- Step 213 was a plain pull of group 29 (13197 at 0.76 -385.46, 13.4 yd from group 28's 11453 at -10.348 -393.132):
--   the tank fought it 9-14 yd from group 28 and group 28 was on the party after the kill. It is a stand pull from
--   the existing move 25 -400, 36.0 yd from group 28.
-- Rows only: 375 steps, 94 pull groups, 304 unit rows; leg 0 seq 172-193 shift by one and every other row is unchanged.
-- Idempotent: leg 0 seq >= 172 is deleted and inserted again and leg 1 seq 18 is keyed by (plan, leg, seq); never edit
--   this file once applied; add a newer migration.
-- dire_maul_east: map 429, 4 legs, 375 steps, 94 pull groups, 304 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_east' AND `leg` = 0 AND `seq` >= 172;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_east' AND `leg` = 0 AND `seq` >= 172;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_east', 0, 172, 'move', 0, -60.000, -455.000, -58.400, 0.000, 0, 0, 0, 0, '', 'pull group 46 stand: west of the pack, group 47 stays 46 yd off', 0),
('dire_maul_east', 0, 173, 'pull', 0, -31.050, -466.970, -58.440, 5.500, 0, 0, 8192, 0, '13196,13197', 'pull group 46: stand pull from the move before it (the melee pull drew group 47, 15 yd off, dme-full3-0956)', 0),
('dire_maul_east', 0, 174, 'move', 0, -20.000, -440.000, -58.400, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 175, 'pull', 0, -8.510, -456.910, -58.630, 11.500, 0, 0, 0, 0, '13276,11457', 'pull group 47', 0),
('dire_maul_east', 0, 176, 'pull', 0, 50.560, -454.020, -58.430, 5.000, 0, 0, 0, 0, '13197', 'pull group 48', 0),
('dire_maul_east', 0, 177, 'move', 0, 30.000, -455.000, -58.400, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 178, 'move', 0, 55.000, -448.000, -58.400, 0.000, 0, 0, 0, 0, '', 'pull stand', 0),
('dire_maul_east', 0, 179, 'pull', 0, 71.050, -426.360, -58.420, 10.000, 0, 0, 0, 0, '11454,11455,11456,11452,11453', 'pull group 49; with the satyrs 4290262/4290269 (11452/11453: 5.6 and 11.9 yd from the camp), from the stand at 55 -448', 0),
('dire_maul_east', 0, 180, 'move', 0, 55.000, -448.000, -58.400, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 181, 'pull', 0, 86.450, -450.510, -56.930, 5.000, 0, 0, 1, 0, '11456', 'pull group 50', 0),
('dire_maul_east', 0, 182, 'move', 0, 93.067, -452.800, -56.785, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 183, 'move', 0, 104.267, -457.333, -53.851, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 184, 'move', 0, 105.867, -458.933, -53.851, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 185, 'move', 0, 110.400, -470.133, -50.918, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 186, 'move', 0, 110.400, -473.067, -50.651, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 187, 'move', 0, 105.867, -484.267, -47.718, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 188, 'move', 0, 104.267, -485.867, -47.718, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 189, 'move', 0, 93.067, -490.400, -44.785, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 190, 'move', 0, 46.133, -490.400, -38.651, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 191, 'move', 0, 2.133, -490.133, -36.251, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 192, 'move', 0, 1.067, -484.000, -36.251, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_east', 0, 193, 'pull', 0, -1.440, -435.030, -37.940, 5.400, 0, 0, 0, 0, '13276,11457', 'pull group 51', 0),
('dire_maul_east', 0, 194, 'boss', 11490, -34.983, -448.000, -37.879, 0.000, 0, 0, 262144, 0, '', 'boss', 0);
UPDATE `ai_dungeon_step` SET `flags` = 8192, `param` = 0, `comment` = 'pull group 29: stand pull from the move before it (25 -400, 36 yd from group 28; dme-full3-0956)' WHERE `plan` = 'dire_maul_east' AND `leg` = 1 AND `seq` = 18;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_east', 0, 173, 0, 13196, -36.070, -466.930, -58.440, 'pack', ''),
('dire_maul_east', 0, 173, 1, 13197, -26.030, -467.010, -58.440, 'pack', ''),
('dire_maul_east', 0, 175, 0, 13276, -13.787, -458.356, -58.624, 'pack', ''),
('dire_maul_east', 0, 175, 1, 13276, -10.474, -453.224, -58.623, 'pack', ''),
('dire_maul_east', 0, 175, 2, 13276, -11.998, -461.027, -58.627, 'pack', ''),
('dire_maul_east', 0, 175, 3, 11457, -7.676, -456.852, -58.626, 'pack', ''),
('dire_maul_east', 0, 175, 4, 13276, -3.900, -453.118, -58.626, 'pack', ''),
('dire_maul_east', 0, 175, 5, 13276, -3.248, -458.904, -58.630, 'pack', ''),
('dire_maul_east', 0, 176, 0, 13197, 50.560, -454.020, -58.430, 'pack', ''),
('dire_maul_east', 0, 179, 0, 11454, 68.800, -428.050, -58.420, 'pack', ''),
('dire_maul_east', 0, 179, 1, 11455, 70.080, -430.550, -58.420, 'pack', ''),
('dire_maul_east', 0, 179, 2, 11456, 72.670, -432.880, -58.420, 'pack', ''),
('dire_maul_east', 0, 179, 3, 11452, 74.955, -417.913, -58.599, 'pack', ''),
('dire_maul_east', 0, 179, 4, 11453, 68.729, -422.430, -58.602, 'pack', ''),
('dire_maul_east', 0, 181, 0, 11456, 86.450, -450.510, -56.930, 'pack', ''),
('dire_maul_east', 0, 193, 0, 13276, -0.310, -437.867, -37.961, 'pack', ''),
('dire_maul_east', 0, 193, 1, 13276, -4.141, -437.184, -37.960, 'pack', ''),
('dire_maul_east', 0, 193, 2, 13276, 2.824, -436.724, -37.960, 'pack', ''),
('dire_maul_east', 0, 193, 3, 11457, -1.570, -434.670, -37.780, 'pack', ''),
('dire_maul_east', 0, 193, 4, 13276, -6.084, -433.570, -37.962, 'pack', ''),
('dire_maul_east', 0, 193, 5, 13276, 1.454, -433.333, -37.962, 'pack', ''),
('dire_maul_east', 0, 193, 6, 13276, -2.227, -431.869, -37.962, 'pack', ''),
('dire_maul_east', 0, 194, 0, 11490, -34.983, -448.000, -37.879, 'boss', '');
COMMIT;
