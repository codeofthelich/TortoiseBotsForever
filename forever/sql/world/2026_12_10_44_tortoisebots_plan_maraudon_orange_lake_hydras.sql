-- Maraudon (orange) plan, leg 4 seq 112-114 after live run maro-full5-0659 (issue #946, 2026-12-10): the two Thessala Hydras
--   12207 on the lake floor are left alone.
-- The run paused at step 715 (leg 4 seq 112): "cmd move 0.0 -405.3 -205.5 refused: unreachable: The lead bot's way to that
--   point crosses or ends in liquid (lava or water): no walkable path avoids it." with "wade hop ... depth=9.9 yd ... (39 of 44
--   samples wet, refused)": the row swam 163 yd across the lake to the floor under pull group 7, and the lake surface is
--   z -196.5 with both hydras 10-12 yd below it (out of reach from the surface, like BFD's Threshfins in bfd-full4-0215).
-- They are optional trash: no gate needs them, and seq 115 returns to the same shore point (-23.200 -430.933 -194.795). The
--   party now stays on the shore: seq 112 moves to that point and seq 113/114 are plain moves on it, their unit rows deleted.
-- maraudon_orange: map 349, 7 legs, 944 steps, 141 pull groups, 400 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -23.200, `y` = -430.933, `z` = -194.795, `flags` = 0, `comment` = 'lake hydras left alone: the party stays on the shore (maro-full5-0659)' WHERE `plan` = 'maraudon_orange' AND `leg` = 4 AND `seq` = 112 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0, `param` = 0, `x` = -23.200, `y` = -430.933, `z` = -194.795, `flags` = 0, `comment` = 'Thessala Hydra left alone (lake floor, out of reach from the surface; maro-full5-0659)' WHERE `plan` = 'maraudon_orange' AND `leg` = 4 AND `seq` = 113 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0, `param` = 0, `x` = -23.200, `y` = -430.933, `z` = -194.795, `flags` = 0, `comment` = 'Thessala Hydra left alone (lake floor, out of reach from the surface; maro-full5-0659)' WHERE `plan` = 'maraudon_orange' AND `leg` = 4 AND `seq` = 114 AND `kind` = 'pull';
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_orange' AND `leg` = 4 AND `seq` = 113;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_orange' AND `leg` = 4 AND `seq` = 114;
COMMIT;
