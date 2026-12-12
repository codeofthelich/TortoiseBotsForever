-- dire_maul_north: map 429, 5 legs, 166 steps, 69 pull groups, 240 unit rows (no step added or dropped)
--
-- The live run dmn-full5-0836 (2026-12-10, level 58) passed steps 0-42 but stopped at step 43: after the group 7 fight the lead
-- stood at 276.9 82.0 -2.6, and two "cmd move 297.1 82.7 -4.0 refused: unreachable" answers followed (no navmesh route reached
-- it). Group 7 sits in a dead-end side room (Gordok Brutes 11441 at 262.402 94.827 and 253.919 101.484, Mage-Lord 11444 at
-- 253.062 92.799): no other row's point comes within 30 yd of its spawns and no walk within 20 yd, and nothing after it needs it
-- dead, so the room is left alone.
--
-- The fix: leg 0 seq 41 (move), seq 42 (pull group 7, its three unit rows deleted) and seq 43 (move) become plain move rows on
-- the point of the row before them (seq 40 306.667 72.533 -3.962), so the route walks the corridor and never steps into the room.
--
-- Idempotent: keyed by (plan, leg, seq); never edit this file once applied; add a newer migration.
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0.000, `param` = 0, `flags` = 0,
`x` = 306.667, `y` = 72.533, `z` = -3.962,
`comment` = 'group 7 left alone: a dead-end side room, its walk back had no navmesh path (dmn-full5-0836)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 41;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0.000, `param` = 0, `flags` = 0,
`x` = 306.667, `y` = 72.533, `z` = -3.962,
`comment` = 'group 7 left alone: a dead-end side room, its walk back had no navmesh path (dmn-full5-0836)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 42;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `entries` = '', `radius` = 0.000, `param` = 0, `flags` = 0,
`x` = 306.667, `y` = 72.533, `z` = -3.962,
`comment` = 'group 7 left alone: a dead-end side room, its walk back had no navmesh path (dmn-full5-0836)'
WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 43;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_north' AND `leg` = 0 AND `seq` = 42;
COMMIT;
