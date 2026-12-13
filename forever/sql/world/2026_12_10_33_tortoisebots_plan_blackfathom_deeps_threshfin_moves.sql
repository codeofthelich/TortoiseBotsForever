-- blackfathom_deeps: map 48, 7 legs, 381 steps, 145 pull groups, 202 unit rows, 8 way-back rows
--
-- bfd-full4-0215 (2026-12-10, level 26): leg 4 seq 0, a swim move to the pool-floor spawn of Deep Pool Threshfin 4827 (guid
-- 20027400), made the party swim at the surface (z -30.5) with the fish 6.4 yd below; three ~180 s pauses followed ("no engaged
-- unit lost hp in 60 s", 4827 at 88/95/97 %) and no member could hit it back. Leg 4 seq 8 and 15 pull two more pool-floor
-- Threshfins the same way. Threshfins are optional trash (no gate, no need; 5 of the map's 8 are not in the plan), so seq 0
-- moves to the dry floor point of seq 5 (walked in bfd-full2-1836) and the three pulls become moves at the point of the row
-- before each; the party does not move on them. No step is added or dropped: leg 4 stays seq 0..53.
-- Idempotent: keyed by (plan, leg, seq); never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 1;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 8;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 15;
UPDATE `ai_dungeon_step` SET `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'to: the dry floor north of pull group 1; the Threshfin pool is left alone (bfd-full4-0215)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 0 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0, `param` = 0, `x` = -716.800, `y` = -90.933, `z` = -29.831, `flags` = 0, `comment` = 'Deep Pool Threshfin left alone (pool floor, out of reach from the surface; bfd-full4-0215)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 1 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0, `param` = 0, `x` = -733.630, `y` = -64.980, `z` = -36.140, `flags` = 0, `comment` = 'Deep Pool Threshfin left alone (pool floor, out of reach from the surface; bfd-full4-0215)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 8 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0, `param` = 0, `x` = -721.460, `y` = -80.000, `z` = -37.700, `flags` = 524288, `comment` = 'Deep Pool Threshfin left alone (pool floor, out of reach from the surface; bfd-full4-0215)' WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 15 AND `kind` = 'pull';
COMMIT;
