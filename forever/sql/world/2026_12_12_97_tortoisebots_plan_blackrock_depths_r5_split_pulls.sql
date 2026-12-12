-- blackrock_depths: map 230, 10 legs, 932 steps, 251 pull groups, 937 unit rows
-- Blackrock Depths round-5 plan fix after the eight live segments brd4-a..h (2026-12-12, level 56, AutoCc=0 StandPullPreCc=0
--   StallGuards=1). Rows updated in place, no row count change, idempotent; one transaction.
-- Leg 1 seq 69-75 (brd4-a): the walk to 589.867 -273.333 passed 7.7 yd from group 14, which is now a stand pull from
--   600 -256 (24.6-33.9 yd); groups 11, 12 and 13 follow. The 589.867 -256.533 stand was 18.4 yd from group 12, which is
--   pulled after it, and no stand for group 11 keeps 25 yd from group 12 and from patrol lane 800477380, so group 11 keeps
--   a plain pull.
-- Leg 1 seq 233-237 (brd4-b): the plain pull of folded groups 3+4 fought 12-17 yd from the Blazing Fireguard patrol lane
--   800477930 and the patroller joined; groups 3+4 are a stand pull from 600 -10 (25.1-40.5 yd), then group 17 is pulled
--   before group 2. The 576 0 stand was 13.9 yd from the group 17 patroller lane 800477950. The patrol pull keeps no
--   no-walk flag: from the stand nothing came into shot in 600 s.
-- Leg 7 seq 16-17 (brd4-f): the 702.933 -124.267 -> 738.289 -88.911 hop routed back down the ramp; leg 7 walks the two
--   points leg 4 walks the other way.
-- Leg 9 seq 4-5 (brd4-h): the plain pull of group 2 at its pack drifted south into group 4, Moira and the Emperor; group 2
--   is pulled north to the group 7 approach point, of which the stand is 33.1 yd.
-- Idempotent: every row is keyed by plan, leg and seq. Never edit this file once applied; add a newer migration.
START TRANSACTION;

UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 600.000, `y` = -256.000, `z` = -37.665, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'stand for group 14 (24.6-33.9 yd); the old walk to 589.867 -273.333 passed 7.7 yd from it (brd4-a)', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 69;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 596.320, `y` = -284.250, `z` = -43.020, `radius` = 11.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '8896,8913,8914', `comment` = 'pull group 14 (seq 75 until r5), stand pull from the row before (24.6-33.9 yd)', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 70;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 600.000, `y` = -256.000, `z` = -37.665, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'the stand holds after group 14; group 11 is pulled from here as a plain pull', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 71;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 558.450, `y` = -272.100, `z` = -43.020, `radius` = 15.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '8897,8896,8894', `comment` = 'pull group 11 (seq 70 until r5), plain pull: its point lies on patrol lane 800477380', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 72;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 569.650, `y` = -240.280, `z` = -35.470, `radius` = 16.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '8916,8893,8894', `comment` = 'pull group 12', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 73;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 560.290, `y` = -235.090, `z` = -35.460, `radius` = 7.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '8916', `comment` = 'pull group 13', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 74;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 589.867, `y` = -256.533, `z` = -37.665, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 75;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 600.000, `y` = -10.000, `z` = -70.198, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'stand for groups 3 and 4: the 576 0 stand was 13.9 yd from the group 17 patroller lane 800477950 (brd4-b)', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 233;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 601.830, `y` = 27.180, `z` = -73.270, `radius` = 17.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '8892,8894,8893,8895,8921', `comment` = 'pull groups 3 and 4 (seq 235 until r5), stand pull from the row before (25.1-40.5 yd): their plain pull fought 12-17 yd from lane 800477930 and the patroller joined (brd4-b)', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 234;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 542.420, `y` = 31.460, `z` = -70.610, `radius` = 7.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '8910', `comment` = 'pull group 17 (seq 234 until r5)', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 235;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 650.600, `y` = -48.310, `z` = -73.300, `radius` = 7.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '8910', `comment` = 'the Blazing Fireguard patrol 20047793 (lane 800477930), stand pull from the row before; no StandPullNoWalk: from the stand nothing came into shot in 600 s (brd4-b)', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` = 237;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 700.500, `y` = -126.400, `z` = -45.700, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'via (leg 4 seq 8 point; the 702.933 -124.267 -> 738.289 -88.911 hop routed back down the ramp: brd4-f step 685)', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 7 AND `seq` = 16;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 757.600, `y` = -62.400, `z` = -44.900, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'via (leg 4 seq 7 point; leg 4 walks 757.6 -62.4 -> 700.5 -126.4)', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 7 AND `seq` = 17;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 1385.000, `y` = -760.000, `z` = -92.600, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 2 stand (33.1 yd; groups 0 and 1 dead), also the group 7 approach from the north', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 9 AND `seq` = 4;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 1380.950, `y` = -792.840, `z` = -92.720, `radius` = 7.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '8899', `comment` = 'pull group 2 (seq 4 until r5), stand pull from the row before: its plain pull drifted south into group 4, Moira and the Emperor (brd4-h)', `door` = 0 WHERE `plan` = 'blackrock_depths' AND `leg` = 9 AND `seq` = 5;

DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` >= 70 AND `seq` <= 75;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackrock_depths' AND `leg` = 1 AND `seq` >= 234 AND `seq` <= 235;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackrock_depths' AND `leg` = 9 AND `seq` >= 4 AND `seq` <= 5;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackrock_depths', 1, 70, 0, 8896, 592.506, -280.569, -43.018, 'pack', ''),
('blackrock_depths', 1, 70, 1, 8896, 597.112, -279.821, -43.019, 'pack', ''),
('blackrock_depths', 1, 70, 2, 8913, 592.006, -285.288, -43.019, 'pack', ''),
('blackrock_depths', 1, 70, 3, 8913, 600.961, -282.715, -43.020, 'pack', ''),
('blackrock_depths', 1, 70, 4, 8896, 595.024, -289.124, -43.021, 'pack', ''),
('blackrock_depths', 1, 70, 5, 8914, 600.320, -288.004, -43.022, 'pack', ''),
('blackrock_depths', 1, 72, 0, 8897, 555.384, -268.208, -43.018, 'pack', ''),
('blackrock_depths', 1, 72, 1, 8896, 552.692, -265.121, -43.018, 'pack', ''),
('blackrock_depths', 1, 72, 2, 8896, 561.447, -270.267, -43.018, 'pack', ''),
('blackrock_depths', 1, 72, 3, 8896, 556.481, -276.268, -43.018, 'pack', ''),
('blackrock_depths', 1, 72, 4, 8896, 564.610, -273.643, -43.018, 'pack', ''),
('blackrock_depths', 1, 72, 5, 8894, 560.114, -279.083, -43.018, 'pack', ''),
('blackrock_depths', 1, 73, 0, 8916, 570.107, -244.451, -34.070, 'pack', ''),
('blackrock_depths', 1, 73, 1, 8916, 573.100, -245.279, -34.067, 'pack', ''),
('blackrock_depths', 1, 73, 2, 8916, 577.724, -242.723, -35.477, 'pack', ''),
('blackrock_depths', 1, 73, 3, 8893, 575.489, -238.360, -36.851, 'pack', ''),
('blackrock_depths', 1, 73, 4, 8916, 571.724, -237.314, -36.847, 'pack', ''),
('blackrock_depths', 1, 73, 5, 8894, 565.406, -238.728, -35.505, 'pack', ''),
('blackrock_depths', 1, 73, 6, 8916, 564.052, -232.826, -36.862, 'pack', ''),
('blackrock_depths', 1, 73, 7, 8916, 559.582, -242.593, -34.094, 'pack', ''),
('blackrock_depths', 1, 74, 0, 8916, 560.295, -235.085, -35.458, 'pack', ''),
('blackrock_depths', 1, 234, 0, 8892, 604.827, 30.090, -73.614, 'pack', ''),
('blackrock_depths', 1, 234, 1, 8894, 600.469, 29.536, -73.151, 'pack', ''),
('blackrock_depths', 1, 234, 2, 8893, 605.628, 25.345, -73.674, 'pack', ''),
('blackrock_depths', 1, 234, 3, 8895, 597.316, 26.420, -72.746, 'pack', ''),
('blackrock_depths', 1, 234, 4, 8893, 600.897, 24.485, -73.171, 'pack', ''),
('blackrock_depths', 1, 234, 5, 8921, 608.963, 13.157, -74.023, 'pack', ''),
('blackrock_depths', 1, 235, 0, 8910, 542.424, 31.463, -70.612, 'pack', ''),
('blackrock_depths', 9, 5, 0, 8899, 1380.950, -792.844, -92.721, 'pack', '');

COMMIT;
