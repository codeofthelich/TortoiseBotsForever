-- sunken_temple (map 109), leg 3 jammal'an room, guest run st-leg3-0409 (2026-12-11, level 52): the "pull group 2" step was a
-- plain pull, so the party walked into the pack at -449..-443 -55..-54 and the fight was held 19.5 yd from group 4 and 22-25 yd
-- from group 5 (5271 + the High Priest 5273), the Deathwalkers' Fear scattered the bots south into groups 4/5/6 and the High
-- Priest joined it and summoned skeletons: 3 wipes and 8 deaths, the run paused in a wipe loop at leg jammalan. Group 3's 5263
-- stands inside the same pack, so the room cannot be split by walking. The pull is now a stand pull (flag 8192) from seq 1121
-- at (-478 -50 -90.73), a point the plan already walks between seq 1120 (-485 -50) and its old 1121 (-467 -49.6, on the
-- navmesh): 28.8 yd (3D) from the nearest of its own 5271s, 31.0 yd from group 3's 5263, and 2D 24.2 yd from group 6's nearest
-- 5271, 28.4 yd from group 6's 5263, 30.7 yd from group 5's 5271, 33.2 yd from group 5's High Priest 5273, 37+ yd from group 4
-- and over 55 yd from Jammal'an 5710 (the old pull was fought at the pack, 19.5 yd from group 4). Level is not the cause: the
-- room's trash is 46-51 and the party 52. Only two rows change (seq 1121's point and comment, seq 1122's flag and comment);
-- no step is added or removed, and seq 1123/1124 (group 3) and the pull's unit rows stay as they are.
-- Idempotent: both updates write fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -478.000, `y` = -50.000, `z` = -90.730, `comment` = 'pull group 2 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1121 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `flags` = 8192, `comment` = 'pull group 2 (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1122 AND `kind` = 'pull';
COMMIT;
