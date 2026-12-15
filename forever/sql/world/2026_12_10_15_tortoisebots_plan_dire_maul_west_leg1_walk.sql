-- Dire Maul West (dire_maul_west), legs 0 and 1, after the dmw-full2-2201 live run (2026-12-09, level 58, AutoCc=0 StandPullPreCc=0
-- StallGuards=1; FAIL at step 157 of 482). Every other row of every leg stays as 2026_12_03_93, 2026_12_09_00 and 2026_12_10_11
-- wrote it.
-- dire_maul_west: map 429, 6 legs, 480 steps, 85 pull groups, 265 unit rows
-- What the run met:
--   * Step 94 (leg 0 seq 94, a plain pull of group 20, five units at 92-96 483-492): the party walked 54 yd to it from seq 93
--     (118.07 539.2) and the walk passed 20 yd from group 21 (seq 95), which joined; killers Seether 11469, Sorcerer 11470 and
--     Darter 14398 of group 21, a wipe, pause 2.
--   * Step 157 (leg 1 seq 9, a 'to' move to 29.77 547.14 and, at seq 10, straight back to 91.0 522.67): seq 8 already walks 4 yd past
--     group 0 (11472 at 95.6 509.6), and seq 9/10 cross group 1 (the Phantasm 11475 at 66.9 538.4 at 5.7 yd), group 3/18 (11472 at
--     96.3 546.6) and the leg 3 Phantasm 20300074 (43.4 551.0) before any of them is pulled. Three wipes in 2.5 min to Eldreth
--     Spirit 11472 and Apparition 11471 at 78-98 512-561, pause 3, then the wipe return's teleport to the point of step 158 failed
--     three times and the run stopped.
-- The fix, in plan order:
--   * Group 20's stand cannot stand clear of the upper floor's patrol lanes: the walkable floor west of 11473's lane (800843140, x 104)
--     is too far from the pack, and the lanes of 803001490/-500/-510/-520 and the y 531-535 corridor cover the rest. So the 11473
--     patroller spawn 20084314 (105.613 531.056) is pulled first, by its own stand pull: leg 0 seq 91 is its stand at 127.572 540.348
--     (28.76; the point the walk already reached at seq 92, 23.9 yd flat from the spawn and 52 yd or more from group 21), seq 92 the
--     stand pull (radius 5.5, unit row on its spawn, flag 8192, param 30) like the plan's other 11473 rows. The old moves at seq 91
--     (126.215 534.028) and seq 92 are the stand and its pull now; the stairs walk from seq 90 goes straight to the stand.
--   * Leg 0 seq 93 becomes the group 20 stand at 106.4 513.195 (29.06), the midpoint of the old seq 93 -> seq 94 walk, once the
--     patroller is dead: 23.7-31.8 yd flat from group 20's five units and 27.2-32.7 yd from group 21's three. Seq 94 is a stand pull from it
--     (flag 8192, param 30); its point, radius and unit rows are unchanged, and so is seq 95 (group 21, a plain pull).
--   * Leg 1 seq 8, 9 and 10 (the out-and-back through the Eldreth room) are deleted; none has unit rows. Seq 11 becomes the group 0
--     stand at 101.58 476.6 (-4.396): 22.4, 33.6 and 38.1 yd flat from group 0's units and 55 yd from the lane of 11473 at y 532.
--     Seq 12 is a stand pull from it (flag 8192, param 30), unchanged otherwise. Seq 13 and 14 (the move to 67.0 522.933 and the
--     plain pull of group 1) are unchanged.
--   * Leg 1 seq 15 is new: the move back to the corridor at 67.0 522.933 (-3.429), so the walk from group 1's fight to leg 2 seq 0
--     (-35.0 525.6) no longer passes 7 yd from the Phantasm 20300074. 482 steps - 3 + 1 = 480.
-- Idempotent: keyed by (plan, leg, seq); every UPDATE writes fixed values, the unit row is inserted with ON DUPLICATE KEY UPDATE,
-- the deletes name each seq and seq 15 is deleted before it is inserted. Never edit this file once applied; add a newer migration.

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 127.572, `y` = 540.348, `z` = 28.761, `comment` = 'pull patroller 20084314 stand'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 91 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = 105.613, `y` = 531.056, `z` = 28.602, `radius` = 5.500, `entries` = '11473',
    `param` = 30, `flags` = 8192, `comment` = 'pull patroller 20084314; stand pull from seq 91'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 92 AND `kind` = 'move';
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 0, 92, 0, 11473, 105.613, 531.056, 28.602, 'patrol', '')
ON DUPLICATE KEY UPDATE `entry` = VALUES(`entry`), `x` = VALUES(`x`), `y` = VALUES(`y`), `z` = VALUES(`z`),
    `role` = VALUES(`role`), `comment` = VALUES(`comment`);
UPDATE `ai_dungeon_step` SET `x` = 106.400, `y` = 513.195, `z` = 29.055, `comment` = 'pull group 20 stand'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 93 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `param` = 30, `flags` = 8192, `comment` = 'pull group 20; stand pull from seq 93'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 94 AND `kind` = 'pull';
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 8;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 9;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 10;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 8;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 9;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 10;
UPDATE `ai_dungeon_step` SET `x` = 101.580, `y` = 476.600, `z` = -4.396, `comment` = 'pull group 0 stand'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 11 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `param` = 30, `flags` = 8192, `comment` = 'pull group 0; stand pull from seq 11'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 12 AND `kind` = 'pull';
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 15;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` = 15;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('dire_maul_west', 1, 15, 'move', 0, 67.000, 522.933, -3.429, 0, 0, 0, 0, 0, '', 'back to the corridor (clear of the leg-3 Phantasm)');
COMMIT;
