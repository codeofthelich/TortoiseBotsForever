-- Maraudon (orange) plan, leg 5 from seq 69 on (live run maro-full6-1541, 2026-12-10): the party walks on to Princess Theradras
--   on the dry upper floor; Rotgrip and the two lake-floor hydras are left alone.
-- The run paused at step 929 (leg 5 seq 140, move -25.930 -117.220 -205.430, 313 yd from the south shore, on the lake floor;
--   the lake surface is z -196.5): "cmd move 0.0 -405.3 -205.5 refused: unreachable: The lead bot's way to that point crosses or
--   ends in liquid (lava or water): no walkable path avoids it." Seq 141/142 are the two Thessala Hydras 12207 on the floor
--   (z -206.4 / -204.8) and seq 143 is Rotgrip 13596, whose spawn and waypoint path lie 3-10 yd under the surface (z -199.6 ..
--   -207.0): he is never on land. No gate, door or key needs any of them (Princess Theradras' leg 6 has no door row).
-- The dry way to leg 6 exists and the run already walked it: leg 5 seq 63-68 climb to the upper floor (z -124 .. -128) and seq
--   68 (20.748 -19.953 -127.356) is 60 yd from leg 6 seq 0 (64.985 21.086 -130.125) on the same level; seq 69-139 walk 70 rows
--   back down to the south shore only to start the lake crossing. They are deleted with the lake move, both hydra pulls and the
--   Rotgrip boss row (75 step rows); no seq is renumbered and leg 6 is untouched.
-- Rotgrip (13596) and the two lake-floor hydras are left alone: no row needs them, Rotgrip never leaves the water.
-- Idempotent: the deletes are keyed by (plan, leg, seq >= 69); never edit this file once applied; add a newer migration.
-- maraudon_orange: map 349, 7 legs, 869 steps, 139 pull groups, 397 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_orange' AND `leg` = 5 AND `seq` >= 69;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_orange' AND `leg` = 5 AND `seq` >= 69;
COMMIT;
