-- sunken_temple (map 109), leg 3 Jammal'an room after st-j1-1256 and st-j2-1308 (2026-12-13, level 54, AutoCc=0,
-- StandPullPreCc=0, StallGuards=1): the group 6 fight and its rest ran at the stand and the party walked to the group 5 stand
-- full, but a full-hp 8317 spirit was on it and the fight at that stand drew the High Priest 5273, three Deathwalkers and the
-- Atal'ai Priest 5269 / Mummified Atal'ai 5263, which live only in group 7 west (16 deaths in one run, five in the other).
-- 5273 and 5269 flee for help below 15 % (SmartAI action 25) and CreatureFamilyFleeAssistanceRadius = 30, so a fleer at the
-- group 5 stand (-480 -62) runs to the only live pack within 30 yd of it: group 7 west, 11.2 yd from group 7, which brings its
-- Priest, its Mummified and the second High Priest (from where the fight drifts 5-10 yd south, group 7 west is 24 yd).
-- Group 7 west (5263 + 5271, no fleer) is now killed from its own stand first, at (-500 -78): 27.2 yd from its pair, 40 from
-- group 5, 37.5 from group 7 and 41.7 from group 8, and a rest to the full lines holds on that stand, so nothing alive is
-- within 30 yd of the group 5 stand except group 4, which comes with group 5 anyway. Kill order (kill_first) and CC stay as
-- the plan header has them.
-- seq map (old = the plan after 2026_12_13_11): 1120-1122 unchanged (group 6 stand, pull, rest) | 1123 group 7 west
-- stand (old 1130) | 1124 group 7 west pull (old 1131) | 1125 rest on the group 7 west stand (new) | 1126/1127 group 5
-- stand/pull (old 1123/1124) | 1128/1129 group 4 (old 1125/1126) | 1130 groups 2+3 approach -469 -50 (old 1128; the old
-- 1127 waypoint -475 -57 is dropped, it is 0.9 yd off the straight line) | 1131 groups 2+3 pull (old 1129) | 1132 group 7
-- stand (old 1132, unchanged values) | 1133 group 7 pull unchanged (not touched).
-- Only leg 3 seq 1123-1132 and the unit rows of 1123-1132 change; no seq, step or unit row is added or removed.
-- Idempotent: every statement writes fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -500.000, `y` = -78.000, `z` = -90.730, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 7 west stand (before group 5: the High Priest flees to it)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1123;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -477.860, `y` = -95.770, `z` = -90.830, `radius` = 5.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5263,5271', `comment` = 'pull group 7 west pair (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1124;
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = -500.000, `y` = -78.000, `z` = -90.730, `radius` = 0, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines on group 7 west stand before group 5'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1125;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -480.000, `y` = -62.000, `z` = -90.730, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 5 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1126;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -461.500, `y` = -76.200, `z` = -90.830, `radius` = 5.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5271,5273', `comment` = 'pull group 5 (from its stand; group 4 comes with it)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1127;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -477.000, `y` = -65.000, `z` = -90.730, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 4 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1128;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -450.040, `y` = -77.010, `z` = -90.830, `radius` = 5.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5271', `comment` = 'pull group 4 (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1129;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -469.000, `y` = -50.000, `z` = -90.730, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull groups 2 and 3 approach'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1130;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -446.340, `y` = -54.380, `z` = -90.830, `radius` = 6.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '5271,5263', `comment` = 'pull groups 2 and 3 (one pack)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1131;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -472.000, `y` = -65.000, `z` = -90.730, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 7 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1132;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` BETWEEN 1123 AND 1132;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('sunken_temple', 3, 1124, 0, 5263, -477.877, -93.893, -90.828, 'pack', ''),
('sunken_temple', 3, 1124, 1, 5271, -477.840, -97.653, -90.828, 'pack', ''),
('sunken_temple', 3, 1127, 0, 5271, -459.757, -74.678, -90.828, 'pack', ''),
('sunken_temple', 3, 1127, 1, 5273, -459.898, -77.784, -90.828, 'pack', ''),
('sunken_temple', 3, 1129, 0, 5271, -450.099, -74.562, -90.827, 'pack', ''),
('sunken_temple', 3, 1129, 1, 5271, -449.994, -79.468, -90.827, 'pack', ''),
('sunken_temple', 3, 1131, 0, 5271, -449.691, -55.056, -90.828, 'pack', ''),
('sunken_temple', 3, 1131, 1, 5271, -442.985, -53.711, -90.828, 'pack', ''),
('sunken_temple', 3, 1131, 2, 5263, -447.073, -52.247, -90.828, 'pack', '');
COMMIT;
