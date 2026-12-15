-- Dire Maul West (dire_maul_west), leg 0, after the dmw-full-1813 live run (2026-12-09, level 58, AutoCc=0 StandPullPreCc=0
-- StallGuards=1; FAIL at step 87 of 482). The plan, legs, the other rows of leg 0 and every other leg stay as 2026_12_03_93 and
-- 2026_12_09_00 wrote them.
-- dire_maul_west: map 429, 6 legs, 482 steps, 84 pull groups, 264 unit rows
-- What the run met:
--   * Step 87 (pull group 29, a plain pull at 104.77 469.17, radius 17): the party walked into the room and the fight took six units,
--     group 29's four plus two of group 28, whose units stand 21-26 yd away (all wanderers). Three tries, kills 0 each: first
--     "engaged none; party min 49%; kills 0", then twice a back-off with 8 member deaths in the last 5 min at leg tendris_warpwood,
--     step 88 (104.8 469.2 -4.4); the run stopped at 32 deaths.
--   * Step 27 (pull group 3, a plain pull at 75.78 267.27): it was pulled from the step-26 point 39.667 254.133, which is 22.8 yd from
--     the pylon guardians of group 6 (Arcane Aberration 20084213 at 22.3 268.9; Mana Remnants at 13-24 265-290, owned by steps 31/32),
--     and the fight drifted west into them: deaths to Arcane Aberration 11480 at 7.9 260.6 and 14.4 258.6 and to the treants, a wipe,
--     pause 2. After a resume the same row cleared with "kills 2; party min 67%".
-- The fix, in plan order:
--   * Step 27 is a stand pull (flag 8192) from step 26, which becomes the group 3 stand at 56.0 247.0 (-6.8, a point the approach
--     already walks): 23.4, 29.0 and 33.2 yd from group 3's three units, 40.2 yd from the Aberration 20084213 and 37.9 yd from the
--     treant pair of step 29. Group 3's point, radius and unit rows are unchanged.
--   * Step 87 is a stand pull from step 86 (84.985 449.762 -3.518, unchanged): 23.3-34.8 yd from group 29's four units and 36.6 yd
--     or more from group 28. Group 29's point, radius and unit rows are unchanged.
--   * Group 28 gets its own stand: step 88 becomes the move 97.6 446.0 (-4.4), and the old pull row (124.48 438.03, radius 13.5,
--     entries 11471,11475,11472) moves to step 89 as a stand pull from it, 23.6, 26.3 and 35.7 yd from its three units. The old
--     approach-path move at 124.8 477.8, which walked past both packs, is gone (no step is added or removed: 482 either way), and
--     step 90 onward is unchanged.
-- Idempotent: keyed by (plan, leg, seq); every UPDATE writes fixed values, the unit rows are inserted with ON DUPLICATE KEY UPDATE.
-- Never edit this file once applied; add a newer migration.

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 56.000, `y` = 247.000, `z` = -6.800, `comment` = 'pull group 3 stand'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 26 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `param` = 30, `flags` = 8192, `comment` = 'pull group 3; stand pull from seq 26'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 27 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `param` = 30, `flags` = 8192, `comment` = 'pull group 29; stand pull from seq 86'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 87 AND `kind` = 'pull';
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 88;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 97.600, `y` = 446.000, `z` = -4.400, `radius` = 0.000,
    `entries` = '', `param` = 0, `flags` = 0, `comment` = 'pull group 28 stand'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 88 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `x` = 124.480, `y` = 438.030, `z` = -4.390, `radius` = 13.500,
    `entries` = '11471,11475,11472', `param` = 30, `flags` = 8192, `comment` = 'pull group 28; stand pull from seq 88'
    WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 89 AND `kind` = 'move';
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 0, 89, 0, 11475, 118.562, 435.095, -4.394, 'pack', ''),
('dire_maul_west', 0, 89, 1, 11471, 123.912, 445.730, -4.393, 'pack', ''),
('dire_maul_west', 0, 89, 2, 11472, 130.976, 433.277, -4.384, 'pack', '')
ON DUPLICATE KEY UPDATE `entry` = VALUES(`entry`), `x` = VALUES(`x`), `y` = VALUES(`y`), `z` = VALUES(`z`),
    `role` = VALUES(`role`), `comment` = VALUES(`comment`);
COMMIT;
