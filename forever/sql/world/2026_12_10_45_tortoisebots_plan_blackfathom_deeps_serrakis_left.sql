-- blackfathom_deeps: map 48, 7 legs, 381 steps, 145 pull groups, 201 unit rows, 8 way-back rows
--
-- bfd-full5-0835 (2026-12-10, level 26): leg 4 seq 37 swam into the Deep Pool Threshfin pool on the way to Old Serra'kis. The
-- party at the surface cannot hit a fish (or the boss) on the pool floor (z -36.9 and -50.6) and the run paused twice at step
-- 310: "a fight lasted more than 180 s and no engaged unit lost hp in 60 s (kept on by entry 4827, attackable at 100 % / 93 %)".
-- Old Serra'kis is optional (no gate, no key; leg 5 starts back on the dry ledge at -709.867 0.0 -31.431) and the swim route to
-- him has never been passed, so the pool is left alone: seq 37..51 and 52 become dry moves at the point of the ledge rows the
-- party came up by (seq 36 and 35), seq 53 a move at the point of seq 34 (= leg 5 seq 0), and the boss step's unit row goes.
-- No step is added or dropped: leg 4 stays seq 0..53.
-- Idempotent: keyed by (plan, leg, seq); never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 53;
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 37 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 38 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 39 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 40 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 41 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 42 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 43 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 44 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 45 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 46 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 47 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 48 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 49 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 50 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 51 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = -707.733, `y` = -35.200, `z` = -29.831, `flags` = 0, `comment` = 'Old Serra''kis pool left alone: the party stays on the dry ledge (bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 52 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0, `param` = 0, `x` = -709.867, `y` = 0.000, `z` = -31.431, `flags` = 0, `comment` = 'Old Serra''kis left alone (pool floor, out of reach from the surface; bfd-full5-0835)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 53 AND `kind` = 'boss';
COMMIT;
