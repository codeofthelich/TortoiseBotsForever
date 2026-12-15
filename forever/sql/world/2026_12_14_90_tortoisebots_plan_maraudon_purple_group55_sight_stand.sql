-- Maraudon (purple) leg 0: after live run marap-full4-1718 (2026-12-14, level 48, AutoCc=0, StandPullPreCc=0, StallGuards=1,
-- LosPull=1, from step 0, plan 1513 steps, all bosses dead, 0 wipes): step 153 paused, verbatim "stand 629.0 -147.9 -52.9 has
-- no line of sight to 12222 0x000000000000008d (15.7 yd): the tank's first point with a line of sight is 12.1 yd off the
-- stand, more than 8.0 yd". After the resume the shot went out with "stand pull opened: the tank stands at 622.5 -141.4
-- -53.8, 9.3 yd from the stand"; the rogue died at 623.6 -129.7 (party min 37 %). marap-s11-1324 logged the same no-sight
-- line (15.6 yd) at this stand.
-- The stand at (0,152) moves to the plan's own walk point 622.667 -141.867 -54.261 (old seq 157, mesh 0.00 yd, in
-- forever/data/maraudon-purple-mesh-points.tsv), 0.5 yd from where the tank opened the pull in marap-full4. It is 10.7/15.2
-- yd from the two Creeping Sludges 12222 (spawns 20054661 619.280 -131.684 and 20054663 624.471 -126.815), 25.7/30.7 yd from
-- group 54 (11791, alive until 155), 12.3 yd from the Snake critter 20054665 (excluded in the group-55 test), 42.2 yd from
-- lurker 20054662 and 45.5 yd from lane 800546520's west node (both under the 25 yd floor of
-- test_maraudon_purple_group55_stand). Kind, flags 0 and every other column stay. The full rest (0,151), the pull (0,153)
-- with its two unit rows, every seq, and the counts (6 legs, 1513 steps, 135 pull groups, 392 unit rows) are unchanged.
--
-- maraudon_purple: map 349, 6 legs, 1513 steps, 135 pull groups, 392 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 622.667, `y` = -141.867, `z` = -54.261, `comment` = 'pull stand for group 55: walk point 622.667 -141.867 (seq 157, mesh 0.00 yd), in sight of both sludges (marap-full4-1718 step 153: none from 629.0 -147.9); 42.2 yd from lurker 20054662, 45.5 yd from lane 800546520' WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 152 AND `kind` = 'move';
COMMIT;
