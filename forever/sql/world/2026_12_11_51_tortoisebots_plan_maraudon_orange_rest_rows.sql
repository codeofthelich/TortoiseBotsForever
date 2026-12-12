-- Maraudon (orange) plan after live run maro-full7-2138 (issue #946, 2026-12-11): the rests off the Spewed Larva's lap, out of
--   group 8's reach, and an ordinary rest before three full rests.
-- Step 34 (leg 0 seq 34, full rest) stood where the seq 33 wait_clear left the party (917.64 -337.31), 7.1 yd from the larva's
--   lap 800541270 (node 2 923.8 -340.9): a fresh larva 13533 walked into the rest about once a minute (19 fights "engaged 13533
--   0-22% victim fled; kills 0") and the 60 s cap ran out twice ("rest cap, the party still short ... 45 % healer mana"). A rest
--   row rests where the party stands (it has no walk; the move after it does), so the party now walks back to the bypass point
--   896.9 -313.1 -48.1 (the old seq 26 point, 38.7 yd from the lap), rests the ordinary lines, then the full ones, and pulls
--   group 12 (12219, 29.8 yd off) from that same point; the old seq 37 move onto group 12's spot is dropped.
-- Step 80 (leg 1 seq 20, full rest at 951.68 -84.91) stood 14-15 yd from pull group 8 (12219 + three 12220 vines): they woke
--   during the rest and the cap ran out at 32 % mana. Both rests move to the path point 957.3 -98.9 -63.1 (the old seq 18 point,
--   26.1 yd from the nearest of group 8's four units), and the pull keeps its row and units.
-- Step 98 (leg 2 seq 12, full rest right after the junction vines fight) hit its cap at 37 % mana with no fight in it: a rest row
--   without flag 1048576 runs the ordinary gate (ai/playerbot/DungeonPlanPolicy.h kPlanFlagRestFull) and never pauses at its cap,
--   so an ordinary rest row before the full one gives its own 60 s. Leg 2's full rest stays at 909.333 -160.267 -59.861, and the
--   west ledge pull (with its four unit rows) moves one seq down onto the old seq 14 path point, 1.1 yd from seq 15's.
-- Idempotent: every UPDATE is keyed by (plan, leg, seq, kind) with fixed values and every moved unit row is deleted and
--   inserted, so a second run writes the same rows; never edit this file once applied; add a newer migration.
-- maraudon_orange: map 349, 7 legs, 869 steps, 139 pull groups, 397 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `x` = 896.900, `y` = -313.100, `z` = -48.100, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'off the larva lap before the rests: 38.7 yd from path 800541270, 29.8 yd from group 12 (seq 26 point; maro-full7-2138 step 34: the rest on the wait spot, 7.1 yd from the lap, met a fresh larva every minute and hit its cap twice)' WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 34 AND `kind` = 'rest';
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `x` = 896.900, `y` = -313.100, `z` = -48.100, `radius` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the ordinary lines first; the full rest after it then has its own 60 s (maro-full7-2138 step 34)' WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 35 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = 896.900, `y` = -313.100, `z` = -48.100, `radius` = 0, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines before the pull, off the larva lap' WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 36 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 926.690, `y` = -312.430, `z` = -49.710, `radius` = 5.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '12219', `comment` = 'pull group 12 (from the rest spot 29.8 yd off)' WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 37 AND `kind` = 'move';
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 36;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 37;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('maraudon_orange', 0, 37, 0, 12219, 926.689, -312.426, -49.711, 'pack', '');
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `x` = 957.300, `y` = -98.900, `z` = -63.100, `radius` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the ordinary lines first, on the path point 26.1 yd from group 8 (maro-full7-2138 step 80: the rest at 951.7 -84.9, 14-15 yd from the lasher and vines, woke them and the full rest hit its cap at 32 % mana)' WHERE `plan` = 'maraudon_orange' AND `leg` = 1 AND `seq` = 19 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = 957.300, `y` = -98.900, `z` = -63.100, `comment` = 'rest to the full lines before the pull, 26.1 yd from group 8 (out of its reach)' WHERE `plan` = 'maraudon_orange' AND `leg` = 1 AND `seq` = 20 AND `kind` = 'rest';
UPDATE `ai_dungeon_step` SET `flags` = 0, `comment` = 'rest to the ordinary lines first after the junction vines; the full rest after it then has its own 60 s (maro-full7-2138 step 98: the cap ran out at 37 % mana)' WHERE `plan` = 'maraudon_orange' AND `leg` = 2 AND `seq` = 12 AND `kind` = 'rest';
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = 909.333, `y` = -160.267, `z` = -59.861, `radius` = 0, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines between the junction vines and the west ledge pack' WHERE `plan` = 'maraudon_orange' AND `leg` = 2 AND `seq` = 13 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = 897.529, `y` = -193.860, `z` = -52.514, `radius` = 7.300, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '12220,12219', `comment` = 'pull west ledge vines' WHERE `plan` = 'maraudon_orange' AND `leg` = 2 AND `seq` = 14 AND `kind` = 'move';
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_orange' AND `leg` = 2 AND `seq` = 13;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_orange' AND `leg` = 2 AND `seq` = 14;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('maraudon_orange', 2, 14, 0, 12220, 893.471, -192.021, -52.512, 'pack', ''),
('maraudon_orange', 2, 14, 1, 12220, 897.214, -194.957, -52.388, 'pack', ''),
('maraudon_orange', 2, 14, 2, 12220, 899.508, -188.356, -52.774, 'pack', ''),
('maraudon_orange', 2, 14, 3, 12219, 899.922, -200.105, -52.380, 'pack', '');
COMMIT;
