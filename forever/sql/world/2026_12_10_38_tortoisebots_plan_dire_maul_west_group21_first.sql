-- Dire Maul West (dire_maul_west), leg 0, after the dmw-full4-0856 live run (2026-12-10, level 58, AutoCc=0 StandPullPreCc=0
-- StallGuards=1, 480 rows; FAIL at step 94). Every other row of every leg stays as 2026_12_03_93, 2026_12_09_00,
-- 2026_12_10_11 and 2026_12_10_15 wrote it.
-- dire_maul_west: map 429, 6 legs, 480 steps, 84 pull groups, 264 unit rows
-- What the run met:
--   * Step 92 (the 11473 patroller's stand pull) did nothing: its pack was cleared and the nearest entry left was another
--     formation's Spectre 66.2 yd away. Step 94 (group 20's stand pull from 106.4 513.195) then fought eight units: group 20's
--     five, Darter 14398 of group 21 and two Spectres 11473. The wipe at (102-118, 491-523, 29) had group 21's Seether 11469 and
--     Sorcerer 11470 (116-122 484-488) among its killers. dmw-full2-2201 (a plain pull of group 20) wiped at the same spot the same
--     way, groups 20 (x 92-96) and 21 (x 116-122) flank the x 104 corridor 25 yd apart.
-- The fix, in plan order:
--   * Seq 91 is the upper-floor stand at 127.572 540.348 (28.76); its comment is 'approach path (upper floor)' now.
--   * Seq 92 becomes the group 21 stand at 106.4 513.195 (29.06), the stand step 94 used: 27.3-32.7 yd flat from group 21's
--     three units and 23.7-31.8 yd from group 20's five. The patroller pull and its unit row are gone.
--   * Seq 93 is a stand pull of group 21 (radius 5.0, flag 8192, param 30); its unit rows are the old seq 95 rows. Group 20 is
--     dead-second then: seq 94 is its stand and seq 95 its stand pull (radius 5.4, flag 8192, param 30) with the old seq 94 rows.
--     The dead patroller row's two seqs make room, so the step count stays 480.
-- Idempotent: keyed by (plan, leg, seq); the unit rows of the four seqs are deleted before their rows are inserted, and the kind
-- guards of the seqs that change kind keep a second run writing the same rows. Never edit this file once applied; add a newer
-- migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 92;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 93;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 94;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 95;
UPDATE `ai_dungeon_step` SET `comment` = 'approach path (upper floor)'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 91 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 106.400, `y` = 513.195, `z` = 29.055, `radius` = 0,
    `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 21 stand'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 92 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = 119.980, `y` = 487.420, `z` = 28.600, `radius` = 5.000, `param` = 30,
    `flags` = 8192, `entries` = '11469,14398,11470', `comment` = 'pull group 21; stand pull from seq 92'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 93 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 106.400, `y` = 513.195, `z` = 29.055, `radius` = 0,
    `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 20 stand'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 94 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = 94.730, `y` = 487.190, `z` = 28.600, `radius` = 5.400, `param` = 30, `flags` = 8192,
    `entries` = '11477,11469,11470,11476,14398', `comment` = 'pull group 20; stand pull from seq 94'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 95 AND `kind` = 'pull';
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 0, 93, 0, 11470, 121.059, 488.502, 28.684, 'pack', ''),
('dire_maul_west', 0, 93, 1, 14398, 116.503, 487.873, 28.602, 'pack', ''),
('dire_maul_west', 0, 93, 2, 11469, 121.780, 484.354, 28.602, 'pack', '');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 0, 95, 0, 14398, 96.078, 487.044, 28.602, 'pack', ''),
('dire_maul_west', 0, 95, 1, 11469, 92.388, 489.253, 28.602, 'pack', ''),
('dire_maul_west', 0, 95, 2, 11470, 92.530, 484.794, 28.602, 'pack', ''),
('dire_maul_west', 0, 95, 3, 11477, 96.400, 483.046, 28.602, 'pack', ''),
('dire_maul_west', 0, 95, 4, 11476, 96.256, 491.803, 28.602, 'pack', '');
COMMIT;
