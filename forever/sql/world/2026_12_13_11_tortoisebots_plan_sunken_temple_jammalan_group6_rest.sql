-- sunken_temple (map 109), leg 3 Jammal'an room after st-r6b-1950 and st-r5c-0554 (2026-12-13, level 54, AutoCc=0,
-- StandPullPreCc=0, StallGuards=1): the run walked from the group 6 fight straight to the group 5 stand while the dead
-- 5271's 8317 spirits and the High Priest's 8324 skeletons were still up and the party was not full. In st-r6b-1950 the
-- priest died at global 2929, right after the group 6 fight (2927, whose fight-end read "engaged none; kills 0" because
-- group 5 had come with group 6) and after the tank hold lifted when the mage had attackers for 3 s; st-r5c-0554 wiped
-- there (five deaths, 8324 and 8317 in the fight) and st-r5d-0553 survived the same step at 6 % minimum, having reached it
-- 28 s after a fight that ended at 64 %. 5271 summons its spirit 8317 when it dies and the High Priest 5273 summons the
-- skeleton 8324, so the floor around group 5 is still hostile when it is pulled. Group 6's stand and pull now sit one row
-- earlier (seq 1120 and 1121; the waypoint 5.4 yd from the stand is gone) and seq 1122 is a rest to the full lines on that
-- stand, 42+ yd from group 5 and 40 from group 7 west, so the summoned adds are dead before group 5 is pulled.
-- Only leg 3 seq 1120-1122 and the unit rows of 1120-1122 change; no seq, step or unit row is added or removed.
-- Idempotent: every statement writes fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -500.000, `y` = -60.200, `z` = -90.730, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 6 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1120;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -473.500, `y` = -77.150, `z` = -90.830, `radius` = 8.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '5263,5271', `comment` = 'pull group 6 (from its stand; groups 5 and 4 may come with it)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1121;
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = -500.000, `y` = -60.200, `z` = -90.730, `radius` = 0, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines on group 6 stand: the Deathwalker spirits and skeletons are gone before group 5'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1122;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` BETWEEN 1120 AND 1122;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('sunken_temple', 3, 1121, 0, 5271, -476.669, -74.208, -90.828, 'pack', ''),
('sunken_temple', 3, 1121, 1, 5271, -476.251, -80.873, -90.828, 'pack', ''),
('sunken_temple', 3, 1121, 2, 5263, -467.583, -76.373, -90.828, 'pack', '');
COMMIT;
