-- sunken_temple (map 109), leg 3 jammal'an room, guest run st-full1-1319 (2026-12-11, level 54): the "pull group 4" step was a
-- plain pull walked from the point east of the pack toward the dais, so the party fought at the pack and group 5 joined it (its
-- 5271 at 9.7 yd, the High Priest 5273 at 10.0 yd); the Deathwalkers' Fear scattered the bots east and Ogom 5711 and a Mummified
-- Atal'ai 5263 came too: 4 killed by the 5271 and the mage by the 5263, then a second wipe with Jammal'an and Ogom pulled. Group 5
-- cannot be left standing next to group 4, so both are pulled from ONE stand at (-463 -49.6 -90.73), on the line the plan already
-- walks between seq 1125 (-460 -49.6) and the old seq 1126 (-467 -49.6, on the navmesh): 28.1/32.6 yd (3D) from group 4, 25.3/28.4
-- yd from group 5, 27.2/28.1/34.0 yd from group 6 (seq 1131), 40.9+ yd from group 7 (seq 1133), 67+ yd from groups 8/9, 51.3 yd
-- from Jammal'an 5710 and 57.6 yd from Ogom 5711 (the old fight stood 12-24 yd from the dais). Group 5 is expected to come with
-- group 4 (assist reach), and seq 1129 then finds it dead; if it does not come, seq 1129 pulls it from the same stand. Level is not
-- the cause: the room's trash is 46-51 and the party 54. Only four rows change (seq 1126/1128's point and comment, seq 1127/1129's
-- flag and comment); no seq, step or unit row is added or removed.
-- Idempotent: every update writes fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -463.000, `y` = -49.600, `z` = -90.730, `comment` = 'pull groups 4 and 5 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1126 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `flags` = 8192, `comment` = 'pull group 4 (from its stand; group 5 may come with it)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1127 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `x` = -463.000, `y` = -49.600, `z` = -90.730, `comment` = 'pull group 5 stand'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1128 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `flags` = 8192, `comment` = 'pull group 5 (from its stand)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1129 AND `kind` = 'pull';
COMMIT;
