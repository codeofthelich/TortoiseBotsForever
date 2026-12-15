-- Krol'dok Stronghold, the kroldok-first1-0227 run of 2026-12-14 (level 45, the first live run of the plan): Grox and
--   Zarmok died, leg 2 pull groups 0-3 were cleared (global steps 29-32), 0 deaths, then global step 33 (leg 2 seq 5, the move
--   'pull group 4 approach' at -7312.3 -3995.0 264.5) was held: 258100 of the pack of step 34 stands 16.8 yd from it, inside its
--   reach. The walk up starts by leaving for the leg 1 floor (290 yd away), so the 40 yd approach hops (kApproachHopYd) made no
--   progress; the skip was refused (the point is held) and the run stopped at global 33 of 83 with Nar'gurk not reached.
-- The approach is now -7300.0 -3982.0 263.79: 29.4 yd from 258100 (outside its reach + 8 yd, inside the tank's 30 yd shot),
--   41.8 yd from the nearest other row on its storey (Nar'gurk). The walk to it is 31 move rows at the mesh
--   route's corners from pull group 3's point -7333.0 -3905.6 169.3 to -7280.0 -4010.0, then -7280.0 -3996.0 and the approach:
--   1045.9 yd, every hop a complete path-check on map 3039's ForeverCore tiles, every row 25+ yd from every pack not cleared yet.
-- The route passes through the camps of leg 2 pull groups 8 and 10 (10.9 and 2.4 yd at the closest): those pulls, radii and
--   unit rows move before the route row nearest their camp, the way the Blackfathom Deeps entry walk clears the packs it passes.
-- Rows only: 115 steps, 63 pull groups, 146 unit rows; leg 2 seq 5..46 is written again, legs 0/1/3/4/5 and leg 2 seq 0-4
--   unchanged. Idempotent: leg 2 seq >= 5 is deleted (children first) and inserted again; never edit this file once applied;
--   add a newer migration.
-- kroldok_stronghold: map 3039, 6 legs, 115 steps, 63 pull groups, 146 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'kroldok_stronghold' AND `leg` = 2 AND `seq` >= 5;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'kroldok_stronghold' AND `leg` = 2 AND `seq` >= 5;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('kroldok_stronghold', 2, 5, 'move', 0, -7350.970, -3936.760, 167.960, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 1/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 6, 'move', 0, -7368.980, -3967.940, 167.130, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 2/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 7, 'move', 0, -7392.070, -3994.700, 163.990, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 3/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 8, 'move', 0, -7424.000, -4010.670, 162.370, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 4/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 9, 'move', 0, -7450.990, -4037.660, 156.910, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 5/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 10, 'move', 0, -7477.980, -4064.650, 151.990, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 6/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 11, 'move', 0, -7503.440, -4090.100, 151.970, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 7/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 12, 'move', 0, -7528.890, -4115.560, 151.520, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 8/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 13, 'move', 0, -7537.250, -4148.260, 156.670, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 9/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 14, 'move', 0, -7538.920, -4184.220, 155.930, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 10/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 15, 'move', 0, -7531.700, -4220.120, 152.250, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 11/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 16, 'move', 0, -7508.040, -4246.630, 152.820, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 12/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 17, 'move', 0, -7481.730, -4271.630, 156.150, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 13/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 18, 'move', 0, -7453.500, -4293.970, 157.250, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 14/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 19, 'move', 0, -7424.000, -4309.330, 158.300, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 15/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 20, 'move', 0, -7391.810, -4317.920, 168.870, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 16/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 21, 'move', 0, -7357.910, -4320.220, 171.630, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 17/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 22, 'move', 0, -7322.840, -4313.770, 174.960, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 18/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 23, 'move', 0, -7288.160, -4302.480, 179.900, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 19/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 24, 'move', 0, -7267.290, -4275.700, 188.190, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 20/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 25, 'move', 0, -7256.120, -4241.390, 196.750, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 21/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 26, 'move', 0, -7254.040, -4221.870, 201.110, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 22/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 27, 'pull', 0, -7248.8, -4193.52, 212.23, 13.9, 0, 0, 0, 0, '258100,258038', 'cleared on the way up: leg 2 pull group 10'),
('kroldok_stronghold', 2, 28, 'move', 0, -7253.720, -4193.870, 211.370, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 23/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 29, 'move', 0, -7253.490, -4173.870, 219.430, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 24/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 30, 'move', 0, -7251.710, -4140.070, 234.570, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 25/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 31, 'move', 0, -7249.660, -4113.340, 243.360, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 26/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 32, 'pull', 0, -7243.16, -4085.18, 251.0, 14.6, 0, 0, 0, 0, '258100,258040,258038', 'cleared on the way up: leg 2 pull group 8'),
('kroldok_stronghold', 2, 33, 'move', 0, -7250.490, -4108.370, 245.940, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 27/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 34, 'move', 0, -7264.070, -4074.530, 255.210, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 28/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 35, 'move', 0, -7279.610, -4042.400, 261.810, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 29/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 36, 'move', 0, -7280.000, -4010.000, 263.270, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 30/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 37, 'move', 0, -7280.000, -3996.000, 263.360, 0.000, 0, 0, 0, 0, '', 'leg 2 upper route 31/31 (mesh route pull group 3 -> pull group 4 approach, 1045.9 yd)'),
('kroldok_stronghold', 2, 38, 'move', 0, -7300.000, -3982.000, 263.790, 0.000, 0, 0, 0, 0, '', 'pull group 4 approach (kroldok-first1: the old point -7312.3 -3995.0 264.5 stood 16.8 yd from 258100, inside its reach; this floor point is 29.4 yd out, the walk ends on it)'),
('kroldok_stronghold', 2, 39, 'pull', 0, -7306.28, -4010.69, 264.37, 10.0, 0, 0, 0, 0, '258100', 'pull group 4'),
('kroldok_stronghold', 2, 40, 'pull', 0, -7331.56, -4020.31, 264.45, 10.0, 0, 0, 0, 0, '258100', 'pull group 5'),
('kroldok_stronghold', 2, 41, 'pull', 0, -7326.13, -4033.28, 264.5, 10.0, 0, 0, 0, 0, '258040', 'pull group 6'),
('kroldok_stronghold', 2, 42, 'pull', 0, -7309.99, -4058.73, 263.26, 15.1, 0, 0, 0, 0, '258038,258100,257900', 'pull group 7'),
('kroldok_stronghold', 2, 43, 'pull', 0, -7306.11, -4141.64, 256.17, 13.5, 0, 0, 0, 0, '258100,258040,258038,258104', 'pull group 9'),
('kroldok_stronghold', 2, 44, 'move', 0, -7309.471, -4232.631, 250.04, 0, 0, 0, 0, 0, '', 'pull group 11 approach (the run''s derived stand -7306.9 -4230.1 239.8 cannot be walked to; this floor point 10.8 yd out is the nearest the party''s walk completes)'),
('kroldok_stronghold', 2, 45, 'pull', 0, -7320.57, -4245.01, 245.43, 14.8, 0, 0, 0, 0, '257885', 'pull group 11'),
('kroldok_stronghold', 2, 46, 'boss', 258964, -7317.86, -4019.73, 264.35, 0.0, 0, 0, 0, 0, '', 'boss');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('kroldok_stronghold', 2, 27, 0, 258100, -7249.94, -4191.56, 212.85, 'pack', ''),
('kroldok_stronghold', 2, 27, 1, 258038, -7251.41, -4194.67, 211.32, 'pack', ''),
('kroldok_stronghold', 2, 27, 2, 258038, -7245.05, -4194.34, 212.52, 'pack', ''),
('kroldok_stronghold', 2, 32, 0, 258100, -7242.6, -4080.8, 251.97, 'pack', ''),
('kroldok_stronghold', 2, 32, 1, 258040, -7245.15, -4088.65, 250.77, 'pack', ''),
('kroldok_stronghold', 2, 32, 2, 258038, -7241.73, -4086.1, 250.26, 'pack', ''),
('kroldok_stronghold', 2, 39, 0, 258100, -7306.28, -4010.69, 264.37, 'pack', ''),
('kroldok_stronghold', 2, 40, 0, 258100, -7331.56, -4020.31, 264.45, 'pack', ''),
('kroldok_stronghold', 2, 41, 0, 258040, -7326.13, -4033.28, 264.5, 'pack', ''),
('kroldok_stronghold', 2, 42, 0, 258038, -7313.8, -4055.57, 263.23, 'pack', ''),
('kroldok_stronghold', 2, 42, 1, 258100, -7310.64, -4057.53, 263.17, 'pack', ''),
('kroldok_stronghold', 2, 42, 2, 258038, -7312.77, -4058.91, 263.22, 'pack', ''),
('kroldok_stronghold', 2, 42, 3, 257900, -7307.67, -4061.73, 263.38, 'pack', ''),
('kroldok_stronghold', 2, 42, 4, 258038, -7305.05, -4059.91, 263.29, 'pack', ''),
('kroldok_stronghold', 2, 43, 0, 258100, -7303.6, -4140.44, 256.01, 'pack', ''),
('kroldok_stronghold', 2, 43, 1, 258040, -7305.34, -4140.49, 256.16, 'pack', ''),
('kroldok_stronghold', 2, 43, 2, 258038, -7308.79, -4140.62, 256.45, 'pack', ''),
('kroldok_stronghold', 2, 43, 3, 258104, -7306.72, -4145.02, 256.05, 'pack', ''),
('kroldok_stronghold', 2, 45, 0, 257885, -7315.82, -4244.44, 245.41, 'pack', ''),
('kroldok_stronghold', 2, 45, 1, 257885, -7322.31, -4243.66, 245.44, 'pack', ''),
('kroldok_stronghold', 2, 45, 2, 257885, -7323.58, -4246.92, 245.43, 'pack', ''),
('kroldok_stronghold', 2, 46, 0, 258964, -7317.86, -4019.73, 264.35, 'boss', '');
COMMIT;
