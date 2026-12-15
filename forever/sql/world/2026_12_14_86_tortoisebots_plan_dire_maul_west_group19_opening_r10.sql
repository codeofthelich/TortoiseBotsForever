-- Dire Maul West (dire_maul_west) leg 0, pull group 19 (global step 111 = (0,111)): the healer died at this pull in four runs
-- (dmw-w1-0152, dmw-r1s1-0756, dmw-full1-1051, dmw-r9le-1510). dmw-r9le-1510 ran the r9 rows (stand, rests and pull row at P
-- 71.97 490.646): the run paused at once, "stand 72.0 490.6 -3.5 has no line of sight to 11476 0x0f (23.4 yd): the tank's first
-- point with a line of sight is 14.0 yd off the stand, more than 8.0 yd"; the pack then came onto the members during the pause
-- (rogue, hunter, mage, priest in combat 14:42:48-49, the held tank only at 14:43:10) and the Sorcerer killed the healer.
-- The rests stay at P (26.8+ yd from the pack); the stand moves 7.9 yd up the walk to the room's opening O 70.40 498.40, from
-- where the first point with sight of the Highborne 20300053 is about 6 yd ahead (inside the run's 8 yd rule): 21.8 yd from
-- 20300053, 25.1-27.9 yd from the other four, 27.6+ yd from the wandering ghosts 20300059/20300085/20300086. The pull row keeps
-- the r9 point (the spawn of 20300053, radius 2.5, so it is the pick) and all five unit rows. The tank that stays held while the
-- pack beats the party is run code (fu/held-lead-lift), not this file.
--
-- Idempotent: deletes leg 0 seq 109-112 (units first) and writes the same rows; never edit this file once applied; add a newer
-- migration.
--
-- dire_maul_west: map 429, 6 legs, 594 steps, 112 pull groups, 297 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` BETWEEN 109 AND 112;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` BETWEEN 109 AND 112;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_west', 0, 109, 'rest', 0, 71.97, 490.646, -3.518, 0.0, 0, 0, 1048576, 0, '', 'rest to the full lines at P before pull group 19: 26.8+ yd from the pack, 7.9 yd behind the stand O (dmw-r10, dmw-r9le-1510)', 0),
('dire_maul_west', 0, 110, 'move', 0, 70.4, 498.4, -3.518, 0.0, 0, 0, 0, 0, '', 'pull group 19 stand O at the room opening: first sight point of Highborne 20300053 about 6 yd ahead (P had none within 8 yd, dmw-r9le-1510); 21.8 yd from it', 0),
('dire_maul_west', 0, 111, 'pull', 0, 49.853, 505.727, -3.567, 2.5, 0, 25, 8192, 0, '11476,11470,14398,11469', 'pull group 19 by its Highborne 20300053 (the only unit in the radius) from stand O; its formation brings the other four (dmw-r10)', 0),
('dire_maul_west', 0, 112, 'rest', 0, 71.97, 490.646, -3.518, 0.0, 0, 0, 1048576, 0, '', 'rest to the full lines at P after pull group 19, out of the room (dmw-r10)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 0, 111, 0, 14398, 46.419, 505.894, -3.568, 'pack', ''),
('dire_maul_west', 0, 111, 1, 11470, 47.47, 510.748, -3.568, 'pack', ''),
('dire_maul_west', 0, 111, 2, 11469, 45.562, 510.939, -3.569, 'pack', ''),
('dire_maul_west', 0, 111, 3, 11476, 43.495, 505.769, -3.568, 'pack', ''),
('dire_maul_west', 0, 111, 4, 11476, 49.853, 505.727, -3.567, 'pack', '');
COMMIT;
