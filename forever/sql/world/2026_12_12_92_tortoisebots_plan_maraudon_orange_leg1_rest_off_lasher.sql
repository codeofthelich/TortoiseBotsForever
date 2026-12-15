-- Maraudon (orange) leg 1 after live run maro-s1-0718 (2026-12-12): the full rest moves back to the group 3 stand, 40.4 yd from
--   the wandering Barbed Lasher 20054449, and the walk to that lasher's stand comes right before its pull.
-- Step 69 (leg 1 seq 9, the full rest at 931.0 -158.0 -60.87) stood 16.9 yd from the wandering lasher 20054449 (spawn 942.167
--   -145.379, movetype 1). On arrival at the rest the lasher came by itself ("fighting: kill 12219 first"), the fight drifted east
--   (tank 937.3 -148.1) and the lasher fled at 3 % ("engaged 12219 3% victim fled; kills 0"); the fight was closed and the party
--   rested where it stood (priest 942.9 -165.2, 16.5 yd from group 0's vine 20054324 at 957.23 -157.03; rogue 941.6 -150.8; hunter
--   944.9 -173.7, on the sisters' lap end node 14 at 943.7 -159.3). 9 s into the rest group 0's Constrictor Vines 12220 and the
--   sister pair 11794 joined: priest, mage, rogue and hunter died (Constrictor Vine, Sister of Celebrian), 4 member deaths, 0
--   wipes. maro-full6 and maro-full9 rested in the same row without the lasher coming and their pull of it (the row after the
--   rest) took group 0's vines and the sisters too and was won.
-- Seq 8 becomes that full rest at the seq 6 stand 950.0 -185.0 -63.33 (walked and rested on live at step 66), and seq 9 becomes
--   the move to 931.0 -158.0 -60.87 right before the lasher's pull. From 950.0 -185.0 (2D, forever/data/plans/spawns-map349.tsv
--   and paths-map349.tsv): 40.39 yd from the lasher 20054449, 32.80 yd from the wandering lasher 20054306, 24.85 yd from group 0's
--   nearest vine 20054325, 32.48 yd from group 4's nearest vine 20054320, 26.41 yd from the sisters' lap 800543270 (its node 14 at
--   943.7 -159.3), and no living pack or lane of the plan stands closer than 22 yd. Group 3 (seq 7) is dead when seq 8 runs. The
--   won fight of seq 7 is still followed by a rest row, so the party stops there as before (no fight forward past the stand);
--   AuthoredApproach (runtime/DungeonRunPolicy.h) reads seq 9 as the lasher's stand (a move row right before the pull in the same
--   leg). No unit row changes.
-- Idempotent: every UPDATE is keyed by (plan, leg, seq, kind) with fixed values, so a second run writes the same rows; never edit
--   this file once applied; add a newer migration.
-- maraudon_orange: map 349, 7 legs, 869 steps, 139 pull groups, 397 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'rest', `entry` = 0, `x` = 950.000, `y` = -185.000, `z` = -63.330, `radius` = 0, `item` = 0, `param` = 0, `flags` = 1048576, `timeout_s` = 0, `entries` = '', `comment` = 'rest to the full lines at the group 3 stand, 40.4 yd from the wandering lasher 20054449 (maro-s1-0718 step 69: the rest on the stand 16.9 yd from it drew the lasher, its flight brought group 0 and the sisters, 4 deaths)' WHERE `plan` = 'maraudon_orange' AND `leg` = 1 AND `seq` = 8 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = 931.000, `y` = -158.000, `z` = -60.870, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull stand (walked to right before the pull; the full rest is the row before, off the lasher''s wander reach)' WHERE `plan` = 'maraudon_orange' AND `leg` = 1 AND `seq` = 9 AND `kind` = 'rest';
COMMIT;
