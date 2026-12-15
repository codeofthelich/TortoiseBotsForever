-- Maraudon (purple) leg 0, live run marap-r3-2331 (2026-12-10, level 50, plan 1513 rows, until step 570): three member deaths and
-- two pauses, all on leg 0 rows.
-- Step 121: the step-117 walk met group 61's pack and left the party at 33-34 % mana for the crossroads where lanes 800547210 and
-- 800547330 (stealthed Putridus Shadowstalker 11792) meet lanes 800546820 and 800546930; the mage died to a 11792 at
-- 658.9 -320.4 -51.6, 3 yd from the seq 121 point, and the plan pulled those 11792 only at steps 415 and 416. Steps 118 and 119
-- (the step-117 fight's point 741.867 -332.000) now rest to the ordinary and then to the full lines, so the full rest after them
-- has its own 60 s, and step 121 walks the crossroads as an ambush (flag 1): the two 11792 spawns are its units and it fights what
-- shows. The later pulls of those patrollers stay unchanged.
-- Step 188: the full rest at 766.667 -146.209, 16.8 yd from lane 800545800, ran out at 45 % mana with the party at 100 % health.
-- An ordinary rest at the old step-185 point 758.133 -136.533 (29.7 yd from the lane) now comes first, and step 188 becomes a
-- move to the stand for the patrol pull.
-- Step 221: the stand 792.110 -218.839 -65.510 is 32.7 yd 2D from the lane 800543360's nearest node 820.605 -234.961, so its 50 s
-- lap never came into shot; the 69 s stand wait paused and the plain-pull fallback walked the tank 37.6 yd down into the lower
-- basin. The stand moves onto the step-207 pull centre 810.777 -253.192 -60.538 (group 207's four 12221 die there), 25.1 yd 3D
-- from that lane node and 22.2 yd from the pull's own patroller spawn.
-- Idempotent; never edit this file once applied; add a newer migration.
-- maraudon_purple: map 349, 6 legs, 1513 steps, 139 pull groups, 397 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 118;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 119;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 120;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 121;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 186;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 187;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 188;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 217;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 218;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 219;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 220;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 221;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 222;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 121;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('maraudon_purple', 0, 118, 'rest', 0, 741.867, -332.000, -50.528, 0.000, 0, 0, 0, 0, '', 'rest to the ordinary lines first where the step-117 fight left the party; the full rest after it then has its own 60 s (marap-r3-2331 step 121: the mage walked into the crossroads at 34 % mana and died to a stealthed 11792)'),
('maraudon_purple', 0, 119, 'rest', 0, 741.867, -332.000, -50.528, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines before the crossroads of the 11792 and 13142 lanes (27.5 yd from lane 800546820, the nearest hostile lane)'),
('maraudon_purple', 0, 120, 'move', 0, 692.242, -325.948, -51.393, 0.000, 0, 0, 0, 0, '', 'approach path (the old seq 118 point)'),
('maraudon_purple', 0, 121, 'pull', 0, 656.000, -319.200, -51.861, 5.000, 0, 0, 1, 0, '11792', 'walk through the crossroads as an ambush: the stealthed 11792 of lanes 800547210 / 800547330 fight where they show (marap-r3-2331 step 121: Mxmag killed at 658.9 -320.4)'),
('maraudon_purple', 0, 186, 'rest', 0, 758.133, -136.533, -56.395, 0.000, 0, 0, 0, 0, '', 'rest to the ordinary lines first, 29.7 yd from lane 800545800 (marap-r3-2331 step 188: the full rest at 766.7 -146.2, 16.8 yd from the lane, hit its 60 s cap at 45 % mana)'),
('maraudon_purple', 0, 187, 'rest', 0, 758.133, -136.533, -56.395, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines before the patrol pull, off its lane'),
('maraudon_purple', 0, 188, 'move', 0, 766.667, -146.209, -56.166, 0.000, 0, 0, 0, 0, '', 'approach path'),
('maraudon_purple', 0, 217, 'move', 0, 810.777, -253.192, -60.538, 0.000, 0, 0, 0, 0, '', 'to the lane 800543360 stand on the group 207 spot (marap-r3-2331 step 221: the old stand 792.1 -218.8 is 32.7 yd from the lap, which never came into shot)'),
('maraudon_purple', 0, 218, 'rest', 0, 810.777, -253.192, -60.538, 0.000, 0, 0, 0, 0, '', 'rest to the ordinary lines first at the patrol stand'),
('maraudon_purple', 0, 219, 'rest', 0, 810.777, -253.192, -60.538, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines before the pull (no fight forward past the stand)'),
('maraudon_purple', 0, 220, 'move', 0, 810.777, -253.192, -60.538, 0.000, 0, 0, 0, 0, '', 'pull stand'),
('maraudon_purple', 0, 221, 'pull', 0, 820.605, -234.961, -74.672, 5.000, 0, 0, 8192, 0, '12221', 'pull patrol (path 800543360) from the group 207 spot, 25.1 yd from its lap node 820.6 -235.0 (marap-r3-2331 step 221: never in shot from 792.1 -218.8, and the plain fallback walked the tank into the lower basin)'),
('maraudon_purple', 0, 222, 'wait_clear', 0, 810.777, -253.192, -60.538, 10.000, 0, 0, 0, 300, '', 'wait for the patrol (path 800543360): two laps');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('maraudon_purple', 0, 121, 0, 11792, 665.035, -340.498, -52.486, 'patrol', 'lane 800547210'),
('maraudon_purple', 0, 121, 1, 11792, 607.021, -380.379, -52.019, 'patrol', 'lane 800547330');
COMMIT;
