-- dire_maul_north: map 429, 5 legs, 190 steps, 74 pull groups, 239 unit rows
--
-- dmn-r7b-1507 (2026-12-15, forever-test8, level 58, live/dmn-r3 4269c668e + live edits dmn-r3..dmn-r7) wiped at global 76 =
-- (1,9), the stand pull of pull group 1's Brute from (1,8) 460.8 156.0, fought back at (1,7) 458.133 152.8: the killers were
-- two Brutes 11441 (0x24E, 0x24F) and a Mage-Lord 11444 (0x266), deaths at 446.0-470.9 / 142.9-168.6; dmn-r5b (same row) drew
-- Brute + Mage-Lord, party min 55 %. world.creature_formations (read 2026-12-15 on the test server): pull group 1 is one
-- formation, leader Brute 20134819 + member Mage-Lord 20134862, groupAI 3; pull group 2 is another, leader Mage-Lord 20134870 +
-- member Brute 20134817, groupAI 3. CreatureGroup::MemberEngagingTarget has no range: either unit engaged brings the other, so
-- the r5 split (2026_12_15_19) cannot split group 1. The second Brute was group 2's: the group 1 Mage-Lord casts from beside its
-- spawn 487.189 179.82 (12.9 yd from group 2's Brute) and the fight point 458.133 152.8 is only 42.3/47.8 yd from group 2.
-- Both fight points of group 1 move to group 0's floor 439.642 134.562 -2.499 (the point of (1,5), on the mesh list; group 0 dies
-- at seq 6): 55.1 yd from the Brute, 65.6 from its Mage-Lord, 66.6/73.5 yd from group 2, 6.5 yd below the stand, no other spawn
-- within 50 yd. The Mage-Lord has to come down to the party, and no fight or chase gets within 35 yd of group 2.
--   * (1,7): rest at the deep point (was 458.133 152.8 4.038), the fight point of (1,9);
--   * (1,10): rest at the deep point (was 458.133 152.8 4.038), the fight point of (1,12) (passed when the Mage-Lord died at 76).
-- Every other row stays. Global steps unchanged (74 rest, 76 group 1, 77 rest, 79 Mage-Lord).
--
-- Idempotent: deletes leg 1 seq 7 and 10 (no unit rows) and writes them again; never edit this file once applied; add a newer
-- migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` IN (7, 10);
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` IN (7, 10);
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_north', 1, 7, 'rest', 0, 439.642, 134.562, -2.499, 0, 0, 0, 1048576, 0, '', 'rest to the full lines on the group 0 floor; the fight point of pull group 1 (seq 9): 55.1 yd from its Brute, 65.6 from its Mage-Lord, 66.6/73.5 yd from group 2 (formations, dmn-r7b)', 0),
('dire_maul_north', 1, 10, 'rest', 0, 439.642, 134.562, -2.499, 0, 0, 0, 1048576, 0, '', 'rest to the full lines on the group 0 floor after pull group 1; the fight point of the Mage-Lord pull (seq 12), 66.6/73.5 yd from group 2 (formations, dmn-r7b)', 0);
COMMIT;
