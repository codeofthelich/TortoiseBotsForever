-- sunken_temple (map 109), leg 0 ring before groups 3 and 4, after st-full3-1924 (full run, level 54, AutoCc=0,
-- StandPullPreCc=0, StallGuards=1, DungeonRunLosPull=1; 0 deaths, 0 wipes to step 1638): ONE pause at step 52 (leg 0 seq 52,
-- pull group 3, two Saturated Ooze 5228): "pack left alive: 5708 100% ... at -527.4 22.4 -148.2, 150.1 yd from the lead bot
-- (1 unit alive; 3 re-pulls did not clear it)". 5708 is a Spawn of Hakkar patroller, not a member of group 3: two of them
-- (spawn 20034520, path 800345200; spawn 20033621, path 800336210) walk the ~606 yd ring around groups 3 and 4 in opposite
-- directions (lap 1.7-2.6 yd from group 4, 17-18 yd from the group 3 stand, 6-7 yd from seq 46). One walked into the group 3
-- fight, leashed off at full health along its lap, and the fight record held it; the three re-pulls dragged 5226, 8384 and
-- 8311 of later rows. Their only unit rows were leg 4 seq 67 (step 3148, role patrol), 3000 steps later.
-- Fix: both patrollers are pulled in leg 0 before the ring packs: a pull row (their two spawns as pack unit rows) at lap
-- node 9 (-382.895 45.415, 24.1 yd from the seq 43 path point; 8.4 yd outside the group 27 footprint) and a wait_clear there
-- that binds both spawns by spawn id and pulls each walker as it passes (two laps, 490 s). Leg 4 seq 67 becomes a move at
-- its old point (one unit row binds one spawn); its two unit rows move to leg 0 seq 44.
-- seq map (old = the plan after 2026_12_14_52): leg 0 seq 42-48 rewritten; old 42 (-372.0 21.333, 0.55 yd off the
-- 41 -> 43 line) and old 48 (-429.6 14.933, 0.8 yd from 49) are dropped; old 43-44 -> 42-43, new 44 pull, new 45
-- wait_clear, old 45-47 -> 46-48; seq 49 on and every other leg stay (global steps 49 on unchanged).
-- Rows 42-48 of leg 0 and leg 4 seq 67 are rewritten; 4328 steps, 91 pull groups, 342 unit rows as before.
-- Idempotent: every statement writes fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -374.133, `y` = 20.267, `z` = -148.830, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 42;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -384.000, `y` = 21.333, `z` = -148.630, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 43;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -382.895, `y` = 45.415, `z` = -148.802, `radius` = 5.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '5708', `comment` = 'pull the Spawn of Hakkar patrollers 5708 (spawns 20034520, 20033621) from lap node 9 before groups 3 and 4: one joined the group 3 fight and leashed off (st-full3-1924 pause at step 52)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 44;
UPDATE `ai_dungeon_step` SET `kind` = 'wait_clear', `entry` = 0, `x` = -382.895, `y` = 45.415, `z` = -148.802, `radius` = 3.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 490, `entries` = '', `comment` = 'wait for the two Spawn of Hakkar patrollers (paths 800345200, 800336210: the ~606 yd ring) at lap node 9 and pull each as it walks by: two laps'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 45;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -391.200, `y` = 25.600, `z` = -148.730, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 46;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -394.667, `y` = 25.067, `z` = -147.530, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 47;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -422.933, `y` = 15.200, `z` = -147.530, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'path'
    WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` = 48;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -369.820, `y` = 85.570, `z` = -148.800, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 2 spot: the Spawn of Hakkar patrollers 5708 are pulled in leg 0 (seq 44-45) since st-full3-1924'
    WHERE `plan` = 'sunken_temple' AND `leg` = 4 AND `seq` = 67;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 0 AND `seq` BETWEEN 42 AND 48;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 4 AND `seq` = 67;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('sunken_temple', 0, 44, 0, 5708, -369.819, 85.573, -148.802, 'pack', ''),
('sunken_temple', 0, 44, 1, 5708, -551.933, 46.984, -148.802, 'pack', '');
COMMIT;
