-- Dire Maul West (dire_maul_west) leg 2: pull group 16 before group 15, so the gallery walk west no longer passes group 16.
-- dmw-r5s-2013 (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=1, steps 352-425): step 354, the walk (2,123) -> (2,124)
-- west along the south gallery line, passed 11.0 yd from the Darter 20300140 of group 16 (14.5 yd from 20300139, 16.1 yd from
-- 20300138), which stands alive until its own pull at step 358, and fought it (t=44-89: 11469, 14398, 11470; kills 2). Step 355
-- then wiped the party (t=167-219, the tank, priest, mage and rogue by Eldreth Seethers 11469) when the -20 corridor pack
-- (2,63) joined group 15; that pack was dead in a full run and alive only because the segment's prekill did not reach its 28
-- not-loaded spawns, a segment artifact. Steps 356-425 went on with no more deaths.
-- The party walking west meets group 16 first, so the five rows of leg 2 seq 124-128 swap groups: it pulls group 16 from the
-- east (a plain pull, walking in from (2,123); group 15 is 45.9 yd off that walk), walks to the old group-15 approach point,
-- pulls group 15, and walks back east.
--   seq 124 (step 354): move -21.333 554.667 28.682 -> pull group 16 at 3.7 564.22 28.61 (old seq 128, its three unit rows)
--   seq 125 (step 355): pull group 15 at -47.2 562.24 28.61 -> move -21.333 554.667 28.682 (the old (2,124) point)
--   seq 126 (step 356): move -41.133 558.4 28.682 -> pull group 15 at -47.2 562.24 28.61 (old seq 125, its five unit rows)
--   seq 127 (step 357): move -38.238 556.185 28.725 (unchanged)
--   seq 128 (step 358): pull group 16 at 3.7 564.22 28.61 -> move -21.333 554.667 28.682 (the old (2,124) point)
-- The old (2,126) point -41.133 558.4 is dropped. Row count, pull count and unit-row count do not change and no global step
-- number moves. Flat distances: the walk (2,123) -> (2,124) keeps 27.0 yd off groups 8/9 and 45.9 off group 15 (old 11.0 to
-- group 16); (2,124) -> (2,125) ends 21.5 yd from group 15; the walk back (2,128) -> (2,129) keeps 27.2 yd off groups 8/9.
-- plan_clearance on (2,115,135) falls from 4 findings to 2.
-- Idempotent: deletes leg 2 seq 124-128 (units first) and writes the same rows; never edit this file once applied; add a newer
-- migration.

-- dire_maul_west: map 429, 6 legs, 611 steps, 113 pull groups, 300 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` BETWEEN 124 AND 128;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` BETWEEN 124 AND 128;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_west', 2, 124, 'pull', 0, 3.700, 564.220, 28.610, 5.000, 0, 0, 0, 0, '11469,11470,14398', 'pull group 16 first, walked in from the east (dmw-r5s-2013 step 354: the walk to group 15 passed 11.0 yd from it and fought it)', 0),
('dire_maul_west', 2, 125, 'move', 0, -21.333, 554.667, 28.682, 0.000, 0, 0, 0, 0, '', 'approach path', 0),
('dire_maul_west', 2, 126, 'pull', 0, -47.200, 562.240, 28.610, 6.100, 0, 0, 0, 0, '11476,11477,11470,14398,11469', 'pull group 15', 0),
('dire_maul_west', 2, 127, 'move', 0, -38.238, 556.185, 28.725, 0.000, 0, 0, 0, 0, '', 'walk back east from group 15', 0),
('dire_maul_west', 2, 128, 'move', 0, -21.333, 554.667, 28.682, 0.000, 0, 0, 0, 0, '', 'walk back east: the group 15 approach point, then the r5 south line', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 2, 124, 0, 14398, 3.593, 561.340, 28.605, 'pack', ''),
('dire_maul_west', 2, 124, 1, 11470, -0.182, 565.589, 28.606, 'pack', ''),
('dire_maul_west', 2, 124, 2, 11469, 7.685, 565.722, 28.605, 'pack', ''),
('dire_maul_west', 2, 126, 0, 14398, -47.149, 560.326, 28.612, 'pack', ''),
('dire_maul_west', 2, 126, 1, 11469, -44.752, 564.929, 28.612, 'pack', ''),
('dire_maul_west', 2, 126, 2, 11470, -49.703, 565.461, 28.612, 'pack', ''),
('dire_maul_west', 2, 126, 3, 11476, -42.043, 560.301, 28.611, 'pack', ''),
('dire_maul_west', 2, 126, 4, 11477, -52.353, 560.206, 28.612, 'pack', '');
COMMIT;
