-- Krol'dok Stronghold, the kroldok-r2a-0625 run of 2026-12-14 (level 45, steps 28-end, AutoCc=0 StandPullPreCc=0,
--   StallGuards=1 LosPull=1): the leg 2 upper route worked (Nar'gurk 258964 and leg 3's boss 259281 dead, 26 pulls,
--   0 deaths), then global step 92 (leg 4 seq 0, the move 'to' at -7171.6 -4451.2 244.6) stood exactly on 257888 of
--   the pack of step 93: the point is held, the teleport was not taken, and after one resume the run refused to walk
--   into the pack ("resume would walk into a live pack at -7171.6 -4451.2 244.6") and stopped at global 92 of 114.
-- The leg 4 pull group 0 approach is now -7140.8 -4462.4 243.75: 28.3 yd from the pack's nearest unit 258687 (outside
--   its reach + 8 yd), 33.1 yd from Bossman Toof's row and 97.7 yd from the next row of either leg on its storey.
--   The walk from leg 3's boss (-7247.9 -4493.9 177.5) to it is 19 move rows at map 3039's mesh route's corners:
--   584.4 yd, every hop a complete path-check on the ForeverCore tiles (offline complete, the server's own query
--   normal and at most 0.5 yd short), every route row 25+ yd from every pack not cleared yet (the closest is 27.3 yd).
-- The route passes the camps of leg 4 pull group 9 (8.8 yd at the closest) and leg 5 pull group 0 (15.7 yd): those
--   pulls move right before the route row nearest their camp, the way the Blackfathom Deeps entry walk clears the packs
--   it passes, with their own stand, radius, entries and unit rows. Leg 5's rows after its 'to' point are written again
--   shifted by -1; its boss row stays last.
-- Rows only: 134 steps, 63 pull groups, 146 unit rows; legs 0-3 unchanged, leg 4 and leg 5 seq 1+ written again.
--   Idempotent: leg 4 and leg 5 seq 1+ are deleted (children first) and inserted again; never edit this file once
--   applied; add a newer migration.
-- kroldok_stronghold: map 3039, 6 legs, 134 steps, 63 pull groups, 146 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'kroldok_stronghold' AND `leg` = 4;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'kroldok_stronghold' AND `leg` = 4;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'kroldok_stronghold' AND `leg` = 5 AND `seq` >= 1;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'kroldok_stronghold' AND `leg` = 5 AND `seq` >= 1;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('kroldok_stronghold', 4, 0, 'move', 0, -7239.200, -4487.200, 177.760, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 1/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 1, 'move', 0, -7218.080, -4475.790, 178.250, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 2/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 2, 'move', 0, -7198.750, -4455.080, 191.040, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 3/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 3, 'move', 0, -7178.440, -4431.210, 191.660, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 4/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 4, 'move', 0, -7159.710, -4407.330, 187.680, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 5/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 5, 'move', 0, -7134.200, -4392.330, 187.200, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 6/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 6, 'move', 0, -7107.800, -4382.740, 199.920, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 7/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 7, 'move', 0, -7080.270, -4377.640, 208.360, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 8/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 8, 'pull', 0, -7048.960, -4368.150, 210.560, 15.7, 0, 0, 0, 0, '257885', 'cleared on the way up: leg 4 pull group 9'),
('kroldok_stronghold', 4, 9, 'move', 0, -7051.640, -4379.480, 211.600, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 9/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 10, 'move', 0, -7030.950, -4399.670, 217.100, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 10/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 11, 'move', 0, -7012.300, -4420.560, 215.630, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 11/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 12, 'move', 0, -6993.270, -4444.230, 222.260, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 12/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 13, 'pull', 0, -6969.080, -4460.850, 227.300, 11.8, 0, 0, 0, 0, '257888', 'cleared on the way up: leg 5 pull group 0'),
('kroldok_stronghold', 4, 14, 'move', 0, -6981.810, -4470.990, 231.470, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 13/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 15, 'move', 0, -6993.070, -4498.400, 242.560, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 14/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 16, 'move', 0, -7018.200, -4512.910, 240.870, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 15/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 17, 'move', 0, -7046.360, -4508.240, 241.080, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 16/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 18, 'move', 0, -7073.640, -4501.940, 241.710, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 17/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 19, 'move', 0, -7100.080, -4487.810, 243.040, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 18/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 20, 'move', 0, -7123.820, -4472.960, 243.380, 0.0, 0, 0, 0, 0, '', 'leg 4 upper route 19/19 (mesh route leg 3 boss -> leg 4 pull group 0 approach, 584.4 yd)'),
('kroldok_stronghold', 4, 21, 'move', 0, -7140.780, -4462.350, 243.750, 0.0, 0, 0, 0, 0, '', 'pull group 0 approach (kroldok-r2a-0625: the old point -7171.6 -4451.2 244.6 stood on 257888, inside its reach; this floor point is 28.3 yd out, the walk ends on it)'),
('kroldok_stronghold', 4, 22, 'pull', 0, -7163.510, -4443.260, 244.510, 21.4, 0, 0, 0, 0, '257888,258687', 'pull group 0'),
('kroldok_stronghold', 4, 23, 'move', 0, -7145.689, -4437.448, 183.732, 0, 0, 0, 0, 0, '', 'pull group 1 approach (the run''s derived stand -7144.7 -4439.4 202.3 stands 18.7 yd above the floor; this floor point is the nearest the party''s walk completes outside the pack, 12.2 yd from its nearest member)'),
('kroldok_stronghold', 4, 24, 'pull', 0, -7133.920, -4434.760, 185.370, 10.0, 0, 0, 0, 0, '258687', 'pull group 1'),
('kroldok_stronghold', 4, 25, 'pull', 0, -7186.940, -4365.300, 187.870, 10.0, 0, 0, 0, 0, '258687', 'pull group 2'),
('kroldok_stronghold', 4, 26, 'move', 0, -7200.244, -4395.405, 242.101, 0, 0, 0, 0, 0, '', 'pull group 3 approach (the run''s derived stand -7202.7 -4390.8 226.8 cannot be walked to; this floor point 16.9 yd out is the nearest the party''s walk completes)'),
('kroldok_stronghold', 4, 27, 'pull', 0, -7215.060, -4395.030, 242.920, 12.8, 0, 0, 0, 0, '257888', 'pull group 3'),
('kroldok_stronghold', 4, 28, 'pull', 0, -7225.070, -4384.060, 244.260, 14.4, 0, 0, 0, 0, '258687', 'pull group 4'),
('kroldok_stronghold', 4, 29, 'pull', 0, -7250.230, -4356.680, 245.500, 13.5, 0, 0, 0, 0, '257885', 'pull group 5'),
('kroldok_stronghold', 4, 30, 'pull', 0, -7294.080, -4289.560, 244.620, 15.3, 0, 0, 0, 0, '258687', 'pull group 6'),
('kroldok_stronghold', 4, 31, 'move', 0, -7227.758, -4301.405, 188.962, 0, 0, 0, 0, 0, '', 'pull group 7 approach (the run''s derived stand -7225.7 -4301.4 199.9 stands 11.2 yd above the floor; this floor point is the nearest the party''s walk completes)'),
('kroldok_stronghold', 4, 32, 'pull', 0, -7209.340, -4299.970, 187.170, 13.6, 0, 0, 0, 0, '258102', 'pull group 7'),
('kroldok_stronghold', 4, 33, 'move', 0, -7102.919, -4269.162, 207.969, 0, 0, 0, 0, 0, '', 'pull group 8 approach (the run''s derived stand -7121.5 -4258.9 205.9 cannot be walked to; this floor point 21.4 yd out is the nearest the party''s walk completes)'),
('kroldok_stronghold', 4, 34, 'pull', 0, -7102.300, -4251.050, 209.030, 16.7, 0, 0, 0, 0, '257888', 'pull group 8'),
('kroldok_stronghold', 4, 35, 'boss', 264773, -7166.470, -4441.550, 244.450, 0.0, 0, 0, 0, 0, '', 'boss');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('kroldok_stronghold', 4, 8, 0, 257885, -7044.070, -4365.250, 210.780, 'pack', ''),
('kroldok_stronghold', 4, 8, 1, 257885, -7053.850, -4371.050, 210.330, 'pack', ''),
('kroldok_stronghold', 4, 13, 0, 257888, -6968.960, -4459.110, 227.270, 'pack', ''),
('kroldok_stronghold', 4, 13, 1, 257888, -6969.210, -4462.600, 227.330, 'pack', ''),
('kroldok_stronghold', 4, 22, 0, 257888, -7171.590, -4451.160, 244.640, 'pack', ''),
('kroldok_stronghold', 4, 22, 1, 258687, -7166.690, -4444.340, 244.530, 'pack', ''),
('kroldok_stronghold', 4, 22, 2, 258687, -7159.390, -4441.080, 244.340, 'pack', ''),
('kroldok_stronghold', 4, 22, 3, 257888, -7156.370, -4436.440, 244.530, 'pack', ''),
('kroldok_stronghold', 4, 24, 0, 258687, -7133.920, -4434.760, 185.370, 'pack', ''),
('kroldok_stronghold', 4, 25, 0, 258687, -7186.940, -4365.300, 187.870, 'pack', ''),
('kroldok_stronghold', 4, 27, 0, 257888, -7214.610, -4394.100, 242.810, 'pack', ''),
('kroldok_stronghold', 4, 27, 1, 257888, -7216.750, -4393.470, 242.970, 'pack', ''),
('kroldok_stronghold', 4, 27, 2, 257888, -7213.810, -4397.510, 242.990, 'pack', ''),
('kroldok_stronghold', 4, 28, 0, 258687, -7221.480, -4381.620, 244.290, 'pack', ''),
('kroldok_stronghold', 4, 28, 1, 258687, -7228.670, -4386.490, 244.240, 'pack', ''),
('kroldok_stronghold', 4, 29, 0, 257885, -7247.360, -4354.720, 245.490, 'pack', ''),
('kroldok_stronghold', 4, 29, 1, 257885, -7253.100, -4358.640, 245.500, 'pack', ''),
('kroldok_stronghold', 4, 30, 0, 258687, -7288.970, -4288.510, 244.540, 'pack', ''),
('kroldok_stronghold', 4, 30, 1, 258687, -7299.190, -4290.620, 244.700, 'pack', ''),
('kroldok_stronghold', 4, 32, 0, 258102, -7210.710, -4296.700, 187.300, 'pack', ''),
('kroldok_stronghold', 4, 32, 1, 258102, -7211.260, -4302.700, 187.070, 'pack', ''),
('kroldok_stronghold', 4, 32, 2, 258102, -7206.040, -4300.520, 187.130, 'pack', ''),
('kroldok_stronghold', 4, 34, 0, 257888, -7101.740, -4257.200, 208.970, 'pack', ''),
('kroldok_stronghold', 4, 34, 1, 257888, -7105.390, -4247.260, 209.360, 'pack', ''),
('kroldok_stronghold', 4, 34, 2, 257888, -7098.850, -4255.220, 208.250, 'pack', ''),
('kroldok_stronghold', 4, 34, 3, 257888, -7103.210, -4244.520, 209.550, 'pack', ''),
('kroldok_stronghold', 4, 35, 0, 264773, -7166.470, -4441.550, 244.450, 'boss', '');
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('kroldok_stronghold', 5, 1, 'pull', 0, -6933.120, -4537.150, 242.250, 10.0, 0, 0, 0, 0, '258687', 'pull group 1'),
('kroldok_stronghold', 5, 2, 'pull', 0, -6922.500, -4570.040, 240.590, 13.8, 0, 0, 0, 0, '258687,257885', 'pull group 2'),
('kroldok_stronghold', 5, 3, 'pull', 0, -6886.940, -4573.610, 241.790, 15.4, 0, 0, 0, 0, '257885,257888', 'pull group 3'),
('kroldok_stronghold', 5, 4, 'pull', 0, -6826.600, -4582.670, 241.310, 15.6, 0, 0, 0, 0, '257885', 'pull group 4'),
('kroldok_stronghold', 5, 5, 'boss', 258968, -6831.800, -4583.320, 241.310, 0.0, 0, 0, 0, 0, '', 'boss');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('kroldok_stronghold', 5, 1, 0, 258687, -6933.120, -4537.150, 242.250, 'pack', ''),
('kroldok_stronghold', 5, 2, 0, 258687, -6920.820, -4566.700, 240.690, 'pack', ''),
('kroldok_stronghold', 5, 2, 1, 257885, -6922.840, -4570.300, 240.570, 'pack', ''),
('kroldok_stronghold', 5, 2, 2, 258687, -6923.850, -4573.110, 240.500, 'pack', ''),
('kroldok_stronghold', 5, 3, 0, 257885, -6889.440, -4571.940, 241.640, 'pack', ''),
('kroldok_stronghold', 5, 3, 1, 257888, -6887.220, -4572.310, 241.770, 'pack', ''),
('kroldok_stronghold', 5, 3, 2, 257885, -6887.210, -4578.910, 241.780, 'pack', ''),
('kroldok_stronghold', 5, 3, 3, 257888, -6883.880, -4571.280, 241.970, 'pack', ''),
('kroldok_stronghold', 5, 4, 0, 257885, -6826.030, -4577.180, 241.310, 'pack', ''),
('kroldok_stronghold', 5, 4, 1, 257885, -6827.180, -4588.160, 241.310, 'pack', ''),
('kroldok_stronghold', 5, 5, 0, 258968, -6831.800, -4583.320, 241.310, 'boss', '');
COMMIT;
