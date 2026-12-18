-- sunken_temple (map 109), leg 3 Jammal'an room after st-r4a-2041 and st-r4b-2040 (2026-12-11, level 54): the north line y = -50 does
-- not see into the room, so group 2's stand never brought the pack (four orders, three 600 s "did not come within sight of the
-- stand" pauses) and the tank walked 14 yd off the stand to shoot (a sight blocker around -455..-462, -55..-62); the fight that
-- did happen at group 2's own spot had group 3's 5263 at 3.8 yd, group 4 at 19.5 and group 5 at 22, every dead Deathwalker added
-- an 8317 spirit, the Fear scattered the bots onto groups 4/5's floor and group 7's Priest joined: 3 wipes, 11 deaths. When group
-- 5 was fought at its pack after the third resume, the High Priest 5273, group 6's 5263 at 7.8 yd, spirits and a summoned 6066
-- came too (8 deaths), and Jammal'an 5710 killed two at the dais. Every fight that happens at a pack in the middle of the room has
-- a neighbour within 8-12 yd (G5-G6 7.8, G4-G5 9.7, G4-G7 12.2, G2-G3 3.8), so the room is now cleared OUTSIDE-IN from stands on
-- floor the plan already walks or that is dead by then, each 28-50 yd (2D) from the next living pack.
-- order: group 1 (seq 1119, unchanged) -> 6 -> 5 -> 4 in one assist chain pulled to the WEST, then groups 2 and 3 as one pack
-- (plain pull, nothing within 35 yd alive), then the group 7 west pair and group 7 (pulled NORTH/WEST), group 8 (plain,
-- unchanged), group 9 (stand, west), boss. Stand (x, y) -> nearest own unit, nearest OTHER living unit, Jammal'an 5710:
--   1121/1122 G6 (-500 -60.2): 27.2, 40.3 (G7 west 5263), 77.6
--   1123/1124 G5 (-480 -62.0): 23.9, 31.1 (G2 5271), 58.4
--   1125/1126 G4 (-477 -65.0): 28.5, 28.9 (G7 west 5263), 54.4
--   1129      G2+G3 plain at (-446.34 -54.38): - , 35.8 (G7 5271), 37.0
--   1130/1131 G7 west (-500 -78.0): 27.2, 36.1 (G7 5271), 73.7
--   1132/1133 G7 (-472 -65.0): 27.6, 49.5 (G8 5271), 49.8
--   1135      G8 plain at its pack (unchanged): - , 38.4 (G9), 60+
--   1136/1137 G9 (-467.5 -100.0): 28.2, 43.2 (5710), 43.2
-- Every walk of seq 1120-1138 stays 22 yd or more from every unit still alive at that row. Groups 5 and 4 are expected to come
-- with group 6 (assist chain, 7.8/9.7 yd) and seq 1124/1126 then find them dead; if not, they are pulled from their own stands.
-- Kill order and CC stay as the plan header has them (kill_first 5271). Level is not the cause: the room's trash is 46-51 and
-- the party 54. Only leg 3 rows change (seq 1120-1133, 1136, 1137 and the unit rows of 1120-1133); no seq, step or unit row is
-- added or removed.
-- Idempotent: every statement writes fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = -505.000, `y` = -62.000, `z` = -90.730, `radius` = 0, `flags` = 0, `entries` = '', `comment` = 'west floor (group 1 cleared)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1120;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = -500.000, `y` = -60.200, `z` = -90.730, `radius` = 0, `flags` = 0, `entries` = '', `comment` = 'pull group 6 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1121;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = -473.500, `y` = -77.150, `z` = -90.830, `radius` = 8.000, `flags` = 8192, `entries` = '5263,5271', `comment` = 'pull group 6 (from its stand; groups 5 and 4 may come with it)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1122;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = -480.000, `y` = -62.000, `z` = -90.730, `radius` = 0, `flags` = 0, `entries` = '', `comment` = 'pull group 5 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1123;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = -461.500, `y` = -76.200, `z` = -90.830, `radius` = 5.000, `flags` = 8192, `entries` = '5271,5273', `comment` = 'pull group 5 (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1124;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = -477.000, `y` = -65.000, `z` = -90.730, `radius` = 0, `flags` = 0, `entries` = '', `comment` = 'pull group 4 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1125;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = -450.040, `y` = -77.010, `z` = -90.830, `radius` = 5.000, `flags` = 8192, `entries` = '5271', `comment` = 'pull group 4 (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1126;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = -475.000, `y` = -57.000, `z` = -90.730, `radius` = 0, `flags` = 0, `entries` = '', `comment` = 'pull groups 2 and 3 approach'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1127;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = -469.000, `y` = -50.000, `z` = -90.730, `radius` = 0, `flags` = 0, `entries` = '', `comment` = 'pull groups 2 and 3 approach'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1128;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = -446.340, `y` = -54.380, `z` = -90.830, `radius` = 6.000, `flags` = 0, `entries` = '5271,5263', `comment` = 'pull groups 2 and 3 (one pack)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1129;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = -500.000, `y` = -78.000, `z` = -90.730, `radius` = 0, `flags` = 0, `entries` = '', `comment` = 'pull group 7 west stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1130;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = -477.860, `y` = -95.770, `z` = -90.830, `radius` = 5.000, `flags` = 8192, `entries` = '5263,5271', `comment` = 'pull group 7 west pair (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1131;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = -472.000, `y` = -65.000, `z` = -90.730, `radius` = 0, `flags` = 0, `entries` = '', `comment` = 'pull group 7 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1132;
UPDATE `ai_dungeon_step` SET `flags` = 8192, `entries` = '5271,5273,5263,5269', `comment` = 'pull group 7 (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1133 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = -467.500, `y` = -100.000, `z` = -90.730, `comment` = 'pull group 9 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1136 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `flags` = 8192, `comment` = 'pull group 9 (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1137 AND `kind` = 'pull';
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` BETWEEN 1120 AND 1133;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('sunken_temple', 3, 1122, 0, 5271, -476.669, -74.208, -90.828, 'pack', ''),
('sunken_temple', 3, 1122, 1, 5271, -476.251, -80.873, -90.828, 'pack', ''),
('sunken_temple', 3, 1122, 2, 5263, -467.583, -76.373, -90.828, 'pack', ''),
('sunken_temple', 3, 1124, 0, 5271, -459.757, -74.678, -90.828, 'pack', ''),
('sunken_temple', 3, 1124, 1, 5273, -459.898, -77.784, -90.828, 'pack', ''),
('sunken_temple', 3, 1126, 0, 5271, -450.099, -74.562, -90.827, 'pack', ''),
('sunken_temple', 3, 1126, 1, 5271, -449.994, -79.468, -90.827, 'pack', ''),
('sunken_temple', 3, 1129, 0, 5271, -449.691, -55.056, -90.828, 'pack', ''),
('sunken_temple', 3, 1129, 1, 5271, -442.985, -53.711, -90.828, 'pack', ''),
('sunken_temple', 3, 1129, 2, 5263, -447.073, -52.247, -90.828, 'pack', ''),
('sunken_temple', 3, 1131, 0, 5263, -477.877, -93.893, -90.828, 'pack', ''),
('sunken_temple', 3, 1131, 1, 5271, -477.840, -97.653, -90.828, 'pack', ''),
('sunken_temple', 3, 1133, 0, 5273, -466.500, -94.773, -90.828, 'pack', ''),
('sunken_temple', 3, 1133, 1, 5271, -466.791, -92.113, -90.827, 'pack', ''),
('sunken_temple', 3, 1133, 2, 5263, -466.663, -97.496, -90.828, 'pack', ''),
('sunken_temple', 3, 1133, 3, 5271, -457.244, -97.744, -90.828, 'pack', ''),
('sunken_temple', 3, 1133, 4, 5271, -457.172, -90.047, -90.828, 'pack', ''),
('sunken_temple', 3, 1133, 5, 5271, -448.944, -93.911, -90.828, 'pack', ''),
('sunken_temple', 3, 1133, 6, 5269, -448.423, -91.533, -90.828, 'pack', '');
COMMIT;
