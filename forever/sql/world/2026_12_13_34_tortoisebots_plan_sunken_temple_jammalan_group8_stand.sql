-- sunken_temple (map 109), leg 3 Jammal'an room after st-full2-1752 (full run, level 54, AutoCc=0, StandPullPreCc=0,
-- StallGuards=1): step 2938 (group 7) took two fights and left the healer under 40 % mana, and no rest row follows, so pull
-- 80 (group 8) went out unrested (LightRestAhead starts a rest only under 35 % healer mana). It was pulled from the old
-- approach (-467.5 -100), 28.2 yd from group 9's Deathwalker -444.604 -116.482, and brought group 8 and group 9 together
-- (four Deathwalkers and a Mummified Atal'ai; both rows read "pack cleared" after one fight). A Deathwalker's Fear (5271,
-- smart_scripts id 2) ran the feared tank east to Jammal'an and Ogom, which joined the fight, and it died 14.7 yd from
-- Jammal'an; the healer was back at no mana.
-- Fix: a rest to the full lines holds on the group 7 stand (1134), and group 8 is pulled from a stand (1135) on the plan's
-- own Jammal'an approach point (seq 1274): 27.2 / 31.7 / 31.7 yd from group 8, 55.6 / 61.1 from group 9 and 64.0 from
-- Jammal'an, so a fear run stays in the cleared west half.
-- seq map (old = the plan after 2026_12_13_21): 1134 rest (new) | 1135 group 8 west stand (new) | 1136 group 8 pull
-- (old 1135, now a stand pull 8192) | 1137/1138 group 9 stand/pull (old 1136/1137) | 1139-1141 approach path (old
-- 1138-1140) | old 1141 (-534.133 -69.6, 0.96 yd from old 1140) is dropped.
-- Rows 1134-1141 of leg 3 are rewritten; seq 1142 on and every other leg stay; 4328 steps, 91 pull groups, 342 unit rows as before.
-- Idempotent: every statement writes fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = -472.000, `y` = -65.000, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines on group 7 stand before group 8 (st-full2-1752: pull 80 went out with the healer under 40 % mana)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1134;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -490.667, `y` = -85.333, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 8 west stand (the Jammal''an approach point: 27-32 yd from group 8, 55+ from group 9, 64 from Jammal''an)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1135;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -486.050, `y` = -115.110, `z` = -90.830, `radius` = 13.300, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5263,5271', `comment` = 'pull group 8 (from its west stand; st-full2-1752: from the old approach it brought group 9 and a fear run pulled Jammal''an)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1136;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -467.500, `y` = -100.000, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 9 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1137;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -442.550, `y` = -118.340, `z` = -90.830, `radius` = 12.800, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5271', `comment` = 'pull group 9 (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1138;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -469.333, `y` = -85.333, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1139;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -517.980, `y` = -73.780, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1140;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -533.333, `y` = -70.133, `z` = -90.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1141;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` BETWEEN 1134 AND 1141;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('sunken_temple', 3, 1136, 0, 5271, -486.837, -112.270, -90.828, 'pack', ''),
('sunken_temple', 3, 1136, 1, 5271, -488.346, -116.971, -90.828, 'pack', ''),
('sunken_temple', 3, 1136, 2, 5263, -482.958, -116.101, -90.828, 'pack', ''),
('sunken_temple', 3, 1138, 0, 5271, -440.499, -120.200, -90.828, 'pack', ''),
('sunken_temple', 3, 1138, 1, 5271, -444.604, -116.482, -90.828, 'pack', '');
COMMIT;
