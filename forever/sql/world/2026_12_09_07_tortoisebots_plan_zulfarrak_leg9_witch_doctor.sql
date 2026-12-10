-- zulfarrak: leg 9 seq 2 no longer owns the Witch Doctor spawn 20081598 (TBF #1110).
--
-- Since TBF #996 (2026_12_06_01_tortoisebots_plan_zulfarrak_leg8_pull.sql) the Witch Doctor spawn 20081598 (entry 5650,
-- 1631.850 1158.540 8.992) is a patrol unit of leg 8's pull group 1 (seq 11). Leg 9 seq 2 still carried the same row as
-- its own pull group 1 unit (idx 1), so two pulls owned one spawn. That unit row is deleted: leg 9 seq 2 keeps only its
-- own Witch Doctor at 1643.59 1200.11 (idx 0), and its step row (entries '5650') stays as it is. The older file's comment
-- wording ("owned only by leg 9's first pull") is not edited; this file states the ownership instead.
--
-- Idempotent: the DELETE takes the row away, and a second run deletes nothing.
-- Never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'zulfarrak' AND `leg` = 9 AND `seq` = 2 AND `idx` = 1;
COMMIT;
