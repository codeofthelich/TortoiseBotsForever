-- Dire Maul West (dire_maul_west): the pylon rooms' W pair and r5 guardian are the last ring guardian pull of their room and pull
-- plainly, because their stands have no line of sight to them; the S guardian is pulled first, from its proven stand.
-- dmw-r6m-0633 (level 60, AutoCc=0 StandPullPreCc=0 StallGuards=1 LosPull=1, steps 137-360): step 166 paused on the W pair of
-- leg 0 ("stand 121.0 445.0 28.9 has no line of sight to 11480 (20.5 yd): the tank's first point with a line of sight is 18.3 yd
-- off the stand, more than 8.0 yd"); the same pause came at every earlier run (dmw-r3s-1456, dmw-r4s-1755) and every resume
-- pulled it with 0 deaths. dmw-r4s-1755 step 318 paused the same way on the west room's r5 guardian 11483 (-86.787 430.229 from
-- the stand -104.5 446.5 28.6, first sight 12.2 yd off it). The stand step-off limit is the constant kStandPullStepOffYd = 8.0
-- (runtime/DungeonRunPolicy.h), no row value changes it; no stand can be checked for sight offline (no vmaps here). The test guard
-- dmw_clearance_errors exists because plain pulls in the pylon room met 4-6 guardians at once, so a plain pull is used only for
-- the last guardian pull of a room, when every other ring guardian is owned by an earlier row; AiPlayerbot.DungeonRunLosPull=1
-- makes the tank open from where it has sight (as Blackfathom Deeps (5,18) does).
-- East room, leg 0 seq 165-169: the S guardian 11483 (126.092 416.945) pulled first from the old (0,168) stand, which pulled it
-- clean in dmw-r4s-1755; then the W pair plainly as the last guardian pull of the room, keeping the old (0,165) point as its
-- waiting point.
--   seq 165 (step 166): move 121.000 444.000 28.963 (old (0,168) point), the S guardian's stand
--   seq 166: pull 11483 126.092 416.945 28.684 from the row's unit row (old (0,169), stand pull kept)
--   seq 167: rest 121.000 444.000 28.963
--   seq 168: move 121.000 445.000 28.932 (old (0,165) point), the W pair's waiting point
--   seq 169: pull 11483,11480 at 112.869 420.284 28.684 (old (0,166) point, radius 7.4, its two unit rows), now a plain pull:
--            flags 8192 -> 0 and param 25 -> 0
-- West room, leg 2 seq 88: pylon guardian r5 11483 at -86.787 430.229 28.686 (its unit row), same point and radius, now a plain
-- pull: flags 8192 -> 0 and param 25 -> 0. (2,87) stays the waiting point, (2,89) rest and (2,90) catch-all are unchanged.
-- Row count, pull count and unit-row count do not change and no step number moves.
-- Idempotent: deletes leg 0 seq 165-169 and leg 2 seq 88 (units first) and writes the same rows; never edit this file once
-- applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 611 steps, 113 pull groups, 300 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` BETWEEN 165 AND 169;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` BETWEEN 165 AND 169;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_west', 0, 165, 'move', 0, 121.000, 444.000, 28.963, 0.000, 0, 0, 0, 0, '', 'pull stand for the S guardian (pulled clean from here in dmw-r4s-1755)', 0),
('dire_maul_west', 0, 166, 'pull', 0, 126.092, 416.945, 28.684, 5.000, 0, 25, 8192, 0, '11483', 'pylon guardian S 11483, stand pull from the stand before it (24-28 yd from it, 24 yd or more from every other living guardian), alone ; pulled before the W pair (dmw-r6m-0633 step 166)', 0),
('dire_maul_west', 0, 167, 'rest', 0, 121.000, 444.000, 28.963, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines before the W pair', 0),
('dire_maul_west', 0, 168, 'move', 0, 121.000, 445.000, 28.932, 0.000, 0, 0, 0, 0, '', 'waiting point for the W pair: it sees no 11480 (dmw-r3s/r4s/r6m step 166, step-off 18.3 yd), so the tank opens from first sight', 0),
('dire_maul_west', 0, 169, 'pull', 0, 112.869, 420.284, 28.684, 7.400, 0, 0, 0, 0, '11483,11480', 'pylon guardian W pair: plain pull, the last ring guardians alive; the stand 121.0 445.0 has no line of sight to 11480 (dmw-r6m-0633 step 166), so the tank opens from where it has sight (AiPlayerbot.DungeonRunLosPull)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 0, 166, 0, 11483, 126.092, 416.945, 28.684, 'pack', ''),
('dire_maul_west', 0, 169, 0, 11483, 109.499, 423.100, 28.684, 'pack', ''),
('dire_maul_west', 0, 169, 1, 11480, 116.239, 417.468, 28.684, 'pack', '');
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` = 88;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` = 88;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`, `door`) VALUES
('dire_maul_west', 2, 88, 'pull', 0, -86.787, 430.229, 28.686, 5.000, 0, 0, 0, 0, '11483', 'pylon guardian r5 (20084223): plain pull, the last ring guardian alive; the stand -104.5 446.5 has no line of sight to it (dmw-r4s-1755 step 318, step-off 12.2 yd), so the tank opens from where it has sight (AiPlayerbot.DungeonRunLosPull)', 0);
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 2, 88, 0, 11483, -86.787, 430.229, 28.686, 'pack', '');
COMMIT;
