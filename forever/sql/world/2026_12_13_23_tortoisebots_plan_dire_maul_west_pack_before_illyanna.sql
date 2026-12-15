-- Dire Maul West (dire_maul_west) leg 2 after the dmw-r3s-1456 segment run (level 60, AutoCc=0 StandPullPreCc=0
-- StallGuards=1 LosPull=1, steps 137-296): step 293 = (2,63) pulled Illyanna Ravenoak 11488 first at her spawn
-- -14.613 542.093 and the -20 corridor pack (20300141-20300145: 11476 11469 11477 11470 x2) joined it: three wipes, 17
-- member deaths. Wipe 1: the mage to Eldreth Sorcerer 11469 38 s before the tank, the tank and rogue to Illyanna, the
-- hunter to the Sorcerer and the priest to Skeletal Highborne 11477, at about x -13..-21 y 524-526, inside the pack's
-- spot. Illyanna's spawn is 12.2 yd from the pack's 11477 (spawn 20300143) and her walk to the 10.0 528.0 stand passes
-- about 11 yd from it. The r1 plan had her first too (dmw-r1s2-0756 steps 250/251 fought the same pack and her, 9
-- deaths); dmw-r1s3-0756 killed her from the same stand with 0 deaths once the pack was dead.
-- The pack's stand pull takes param 50: the gate holds that row while another waypoint patrol stands within `param` yd of
-- the lead bot (ai/playerbot/DungeonPlanPolicy.h kPlanFlagStandPull, runtime/DungeonRunPolicy.h PatrolStandPullGate and
-- OtherPatrolHoldFor), and Illyanna's lane 800843810 is within 50 yd of the stand only east of x -37.9, so the pull waits
-- out the east part of her walk and goes out while she is west of it. The hold is bounded at two of her laps (the pulled
-- pack is no plan boss), then the pull goes out with a note.
-- The pack row keeps its old comment and gains a shortened tail: old text plus the full tail is 336 characters and
-- ai_dungeon_step.comment is varchar(255).
-- Old -> new seq (leg 2): 63->66, 64->67, 65->65, 66->63, 67->64. No global step number changes (611 rows).
-- Idempotent: leg 2 seq 63-67 are deleted and written again in one transaction; never edit this file once applied; add a
-- newer migration.

-- dire_maul_west: map 429, 6 legs, 611 steps, 113 pull groups, 300 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` BETWEEN 63 AND 67;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 2 AND `seq` BETWEEN 63 AND 67;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('dire_maul_west', 2, 63, 'pull', 0, -20.031, 528.071, 28.603, 8.500, 0, 50, 8192, 0, '11477,11476,11470,11469', 'corridor five-unit pack at -20 528 (Skeletal/Rotting Highborne, Eldreth Seether and Sorcerers): stand pull from the stand before it (25 yd or more from the pack, the boss and Ferra), alone ; pulled before Illyanna, param 50 keeps her off (dmw-r3s-1456)'),
('dire_maul_west', 2, 64, 'rest', 0, 10.000, 528.000, 29.005, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines before the next stand (no fight forward past the stand)'),
('dire_maul_west', 2, 65, 'move', 0, 10.000, 528.000, 29.005, 0.000, 0, 0, 0, 0, '', 'Illyanna stand (the -20 pack dead first: dmw-r1s3-0756, dmw-r3s-1456)'),
('dire_maul_west', 2, 66, 'boss', 11488, -14.613, 542.093, 28.604, 0.000, 0, 0, 8192, 0, '14308', 'boss'),
('dire_maul_west', 2, 67, 'rest', 0, 10.000, 528.000, 29.005, 0.000, 0, 0, 1048576, 0, '', 'rest to the full lines at Illyanna stand (dmw-w3-0552)');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 2, 63, 0, 11476, -25.198, 529.969, 28.603, 'pack', ''),
('dire_maul_west', 2, 63, 1, 11469, -19.829, 529.807, 28.603, 'pack', ''),
('dire_maul_west', 2, 63, 2, 11477, -15.352, 529.897, 28.602, 'pack', ''),
('dire_maul_west', 2, 63, 3, 11470, -17.616, 525.302, 28.602, 'pack', ''),
('dire_maul_west', 2, 63, 4, 11470, -22.158, 525.380, 28.602, 'pack', ''),
('dire_maul_west', 2, 66, 0, 11488, -14.613, 542.093, 28.604, 'boss', ''),
('dire_maul_west', 2, 66, 1, 14308, -11.665, 544.295, 28.605, 'first', '');
COMMIT;
