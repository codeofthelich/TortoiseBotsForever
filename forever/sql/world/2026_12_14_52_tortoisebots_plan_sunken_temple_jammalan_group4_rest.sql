-- sunken_temple (map 109), leg 3 Jammal'an room after st-r10a-0317 (segment 2880-3082, level 54, AutoCc=0,
-- StandPullPreCc=0, StallGuards=1, DungeonRunLosPull=1): step 2932 (group 5) ended with the party at 23 % and no rest row
-- followed, so the group 4 pull (2934, two Deathwalkers 5271) went out with the healer at 2468/5332 (46 %, 0 at death);
-- the feared tank ran 28.3 yd off the stand to -466.34 -91.2, 3.6 yd from group 7's High Priest 5273, group 7 (its nearest
-- units 12.2-14.5 yd from group 4) joined -> 5 deaths, 1 wipe.
-- Fix: a rest to the full lines holds on the group 5 stand (-486 -62) before group 4, and one on the groups 2+3 approach
-- (-469 -50) before group 7 (the room's biggest pack, 7 units with both priests): 35.7 yd from group 7 at the first rest,
-- 41.8 yd from group 7 at the second. The Atal'ai Deathwalker's Fear interrupt row is in 2026_12_14_53.
-- seq map (old = the plan after 2026_12_13_34): 1114-1131 rewritten; old 1114 (-538.4 -57.867, 2.13 yd from 1113 and
-- 0.71 yd off the 1113 -> 1117 line) and old 1116 (-534.133 -69.6, 0.96 yd from old 1117) are dropped; 1115-1131 move down
-- and 1126 / 1131 are new rests; seq 1132 on and every other leg stay.
-- Rows 1114-1131 of leg 3 are rewritten; seq 1132 on and every other leg stay; 4328 steps, 91 pull groups, 342 unit rows as before.
-- Idempotent: every statement writes fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'wait_object', `entry` = 149431, `x` = -518.154, `y` = -85.235, `z` = -74.488, `radius` = 0.000, `item` = 0, `param` = 1, `flags` = 0, `timeout_s` = 120, `entries` = '', `comment` = 'all six protectors must open the barrier'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1114;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -533.333, `y` = -70.133, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1115;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -526.400, `y` = -70.133, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1116;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -490.570, `y` = -56.630, `z` = -90.830, `radius` = 14.700, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '5263,5271', `comment` = 'pull group 1'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1117;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -500.000, `y` = -60.200, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 6 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1118;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -473.500, `y` = -77.150, `z` = -90.830, `radius` = 8.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5263,5271', `comment` = 'pull group 6 (from its stand; groups 5 and 4 may come with it)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1119;
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = -500.000, `y` = -60.200, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines on group 6 stand: the Deathwalker spirits and skeletons are gone before group 5'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1120;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -500.000, `y` = -78.000, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 7 west stand (before group 5: the High Priest flees to it)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1121;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -477.860, `y` = -95.770, `z` = -90.830, `radius` = 5.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5263,5271', `comment` = 'pull group 7 west pair (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1122;
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = -500.000, `y` = -78.000, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines on group 7 west stand before group 5'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1123;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -486.000, `y` = -62.000, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 5 stand (6 yd west of r8: 35+ yd from groups 2+3 and 7, the High Priest''s flee reach)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1124;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -461.500, `y` = -76.200, `z` = -90.830, `radius` = 5.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5271,5273', `comment` = 'pull group 5 (from its stand; group 4 comes with it)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1125;
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = -486.000, `y` = -62.000, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines on group 5 stand before group 4 (st-r10a-0317: the group 4 pull went out with the healer at 46 % mana and group 7 joined)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1126;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -477.000, `y` = -65.000, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 4 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1127;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -450.040, `y` = -77.010, `z` = -90.830, `radius` = 5.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5271', `comment` = 'pull group 4 (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1128;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -469.000, `y` = -50.000, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull groups 2 and 3 approach'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1129;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -446.340, `y` = -54.380, `z` = -90.830, `radius` = 6.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '5271,5263', `comment` = 'pull groups 2 and 3 (one pack)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1130;
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = -469.000, `y` = -50.000, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines on groups 2 and 3 approach before group 7 (the room''s biggest pack: High Priest, Priest, four Deathwalkers, Mummified)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1131;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` BETWEEN 1114 AND 1131;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('sunken_temple', 3, 1117, 0, 5263, -492.770, -54.566, -90.828, 'pack', ''),
('sunken_temple', 3, 1117, 1, 5271, -487.119, -54.209, -90.828, 'pack', ''),
('sunken_temple', 3, 1117, 2, 5271, -491.812, -61.122, -90.828, 'pack', ''),
('sunken_temple', 3, 1119, 0, 5271, -476.669, -74.208, -90.828, 'pack', ''),
('sunken_temple', 3, 1119, 1, 5271, -476.251, -80.873, -90.828, 'pack', ''),
('sunken_temple', 3, 1119, 2, 5263, -467.583, -76.373, -90.828, 'pack', ''),
('sunken_temple', 3, 1122, 0, 5263, -477.877, -93.893, -90.828, 'pack', ''),
('sunken_temple', 3, 1122, 1, 5271, -477.840, -97.653, -90.828, 'pack', ''),
('sunken_temple', 3, 1125, 0, 5271, -459.757, -74.678, -90.828, 'pack', ''),
('sunken_temple', 3, 1125, 1, 5273, -459.898, -77.784, -90.828, 'pack', ''),
('sunken_temple', 3, 1128, 0, 5271, -450.099, -74.562, -90.827, 'pack', ''),
('sunken_temple', 3, 1128, 1, 5271, -449.994, -79.468, -90.827, 'pack', ''),
('sunken_temple', 3, 1130, 0, 5271, -449.691, -55.056, -90.828, 'pack', ''),
('sunken_temple', 3, 1130, 1, 5271, -442.985, -53.711, -90.828, 'pack', ''),
('sunken_temple', 3, 1130, 2, 5263, -447.073, -52.247, -90.828, 'pack', '');
COMMIT;
