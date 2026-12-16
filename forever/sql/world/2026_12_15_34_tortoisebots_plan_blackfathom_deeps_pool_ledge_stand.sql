-- blackfathom_deeps r19 after bfd-full2-1548 (2026-12-15, level 26, FAILED at global step 95 = leg 1 seq 4, 0 deaths, 0 wipes).
-- Pause 1, step 95 (pull group 3, 4807 20026116 at -327.2 342.3 -53.8 on the Lady Sarevess ledge), verbatim: "the lead bot stands
-- on a navmesh island at -381.3 305.2 -53.6: no path toward the pack at -327.2 342.3 -53.8 (2 straight hops off it did not help)".
-- After group 0 (the 4807 on the pool floor) the lead swam up from -398.5 301.2 -70.1 onto an off-mesh rock: the west pool
-- (floor and surface) has no navmesh route to the ledge (offline ForeverCore path query: incomplete, ends 17.7 yd short).
-- Pause 2 and 3 after each resume: "wipe return refused: the stand of step 92 lies in liquid": the only stand row before the ledge
-- pulls (1,2)..(1,9) was (1,0), the swim point -420.82 333.9 -67.93 in the west pool. bfd-full1-0931 passed only because the
-- lead pulled group 1 from the west surface at -363.5 312.0 and the fight carried it onto the ledge.
-- Fix (no row added or removed): (1,0) is now pull group 0 itself (the old (1,1) row and its unit row, unchanged), and (1,1) is a
-- dry move on the south ledge -326.0 290.0 -52.22: the last stand row before every ledge pull and Lady Sarevess. Offline path query
-- (map 48 tiles): complete from it to groups 1-6, Lady Sarevess and (1,10), and from 9 points 1 yd round it to group 1; 34.3 yd
-- from the nearest ledge pack (group 6), 21.6 yd (2D, 17.8 yd lower) from group 7 on the pool floor, 39.3 yd from her lane.
-- The walk from the pool floor to it is partial (ends 12 yd below it): the move's hop cap then teleports to the dry point.
-- Idempotent: leg 1 seq 0-1 (steps and unit rows) are deleted and written again in one transaction with fixed values; never edit
-- this file once applied; add a newer migration.
-- blackfathom_deeps: map 48, 7 legs, 388 steps, 142 pull groups, 196 unit rows (no step or unit row added or removed)
START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 1 AND `seq` <= 1;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 1 AND `seq` <= 1;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('blackfathom_deeps', 1, 0, 'pull', 0, -411.070, 337.680, -71.360, 7.000, 0, 0, 0, 0, '4807', 'pull group 0 (was seq 1; its swim point -420.8 333.9 -67.9 in the pool was the only stand before the ledge pulls: bfd-full2-1548 wipe return refused, in liquid)'),
('blackfathom_deeps', 1, 1, 'move', 0, -326.000, 290.000, -52.220, 0.000, 0, 0, 0, 0, '', 'dry stand on the south ledge after the pool: navmesh path to every ledge pack and Lady Sarevess; the pool has none (bfd-full2-1548 lead on an island at -381.3 305.2)');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 1, 0, 0, 4807, -411.071, 337.680, -71.359, 'pack', '');
COMMIT;
