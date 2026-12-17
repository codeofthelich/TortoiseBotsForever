-- blackfathom_deeps: map 48, 7 legs, 381 steps, 142 pull groups, 196 unit rows, 8 way-back rows
--
-- bfd-s12-0934 (2026-12-13, level 26, from step 269, build live/bfd-r11): the r11 rows loaded (header 381 = database 381) and
-- steps 283/284 (leg 4 seq 10/11, groups 14/15) were pulled as wanted. All three pauses of the segment were at step 285 = leg 4
-- seq 12 "pull group 4": its 4810 stands at -754.31 -58.17 -29.93 (radius 7), then "pack not cleared: 1 left within 40.0 yd of
-- the pull centre (re-pull 1 of 3)", "waiting for the patroller 4810 0x39 (outside the 7.0 yd radius, spawned 0.0 yd from
-- centre; up to 60 s)", a fight with a member death, re-pull 2 of 3, then "re-pull 3 of 3" at 48.9 yd -> "fighting; joiners 3
-- (entry 4811 x1, 4827 x1, 6047 x1)". The party ended in the water at -727.35 -119.05 -30.56, right above the Threshfin spawn
-- 20027400 (-726.51 -118.25 -36.90): "a fight lasted more than 180 s and no engaged unit lost hp in 60 s (kept on by entry 4827
-- (0x36) attackable at 92 %)", three times. The water release cannot let it go while party members are in the water.
--
-- So group 4's 4810 is a patroller (it was near group 15 at seq 11 and walks down to the pool) and the plain pull's re-pulls
-- follow it there. Group 4 cannot be left alone: leg 5 seq 3 walks onto its spawn and leg 5 seq 4 pulls group 0 10.5 yd from
-- it. It is pulled from a dry west-ledge stand instead: leg 4 seq 12 becomes the stand 22 yd north of group 4's spawn, on the
-- line to the seq 11 pull (35.5 yd from group 5, 65 yd from Threshfin 20026314, 85 yd from 20027400); seq 13 becomes the stand
-- pull of group 4 at the old seq 12 point with its unit row; seq 14 becomes the plain pull of group 5 at the old seq 13 point
-- with its two unit rows. Seq 15 (the north-ledge move that records pool group 6 left alone) stays. No row is added or removed:
-- leg 4 stays 0..53.
--
-- Idempotent: every row keyed by (plan, leg, seq, kind) with literal values, unit rows deleted and written again; never edit
-- this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 13;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 14;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 12;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -751.730, `y` = -36.320, `z` = -29.930, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'stand for group 4: its 4810 patrols to the pool, so it is pulled from the west ledge (bfd-s12-0934 step 285)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 12 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -754.310, `y` = -58.170, `z` = -29.930, `radius` = 7.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '4810', `comment` = 'pull group 4 from the west-ledge stand (stand pull: the tank holds the stand; bfd-s12-0934)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 13 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -723.690, `y` = -58.330, `z` = -37.650, `radius` = 7.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '4810', `comment` = 'pull group 5', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 14 AND `kind` = 'move';
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 4, 13, 0, 4810, -754.310, -58.169, -29.930, 'pack', ''),
('blackfathom_deeps', 4, 14, 0, 4810, -725.366, -60.119, -37.658, 'pack', ''),
('blackfathom_deeps', 4, 14, 1, 4810, -722.013, -56.544, -37.650, 'pack', '');
COMMIT;
