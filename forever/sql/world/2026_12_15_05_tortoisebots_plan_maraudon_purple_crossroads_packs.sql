-- Maraudon (purple) leg 0: after live run marap-full6-0042 (2026-12-15, level 50, AutoCc=0, StandPullPreCc=0, StallGuards=1,
-- LosPull=1, from step 0, plan 1513 steps, stopped from outside at step 978 with bosses 12203/12225/12236 dead, 0 wipes): the
-- tank and the mage died at step 121, the crossroads ambush (flag 1). Verbatim: "Mgwar killed by Putridus Trickster (entry
-- 11791 ...) at 641.4 -312.8 -51.2" and "Mgmag killed by Putridus Trickster (entry 11791 ...) at 662.9 -322.5 -51.3"; the line
-- of sight search found "no point out of their sight within 15.0 yd of the stand (80 read; rejected: 78 seen by a shooter, 2
-- past an uncleared pack)". The ambush point 656.0 -319.2 is 15.6-22.0 yd from pull group 57 (two 12217, a 12216, two 11791,
-- spawns 20054677-20054681) and 18-39 yd from group 59 (spawns 20054691/94/95/96, 20054720, the 11792 20054721); the plan
-- pulled both only on the way back (seq 416, 417), and the run found both packs dead there ("arrived" / "pack cleared"): they
-- died in the step-121 fight. The walk on (old seq 122-124) passes 13.3 yd from group 57. Group 61 (seq 419) is the same case
-- one stop earlier: the old step-117 point 741.9 -332.0 stands 3.6 yd from its 11790, and marap-r3-2331 and this run fought it
-- there unplanned (6 kills, party min 70 %).
-- The three packs are now pulled on the way in, in route order, as the plain pulls they were (same point, radius, entries and
-- unit rows): group 61 at seq 117 (the walk into it replaces the move to 741.9 -332.0; the two rests at that point stay at
-- 118/119), group 59 at seq 121 and group 57 at seq 122, from the seq 120 walk point 692.2 -325.9. The ambush keeps its row
-- and its two patrol units and moves to seq 123; the old seq 122 (0.9 yd from the ambush point) and seq 123 walk points go
-- (the walk 656.0 -319.2 -> 646.7 -287.7 is the same straight corridor). Seq 416, 417 and 419 become moves on their old pull
-- points, so the way back walks the same line. plan_clearance on leg 0 seq 114-126 and 413-421: 36 errors before, 26 after
-- (leg 0: 170 -> 159). The r1 stand at seq 152 (2026_12_14_90) is not touched.
-- Idempotent: one transaction deletes and rewrites leg 0 seq 117, 121, 122, 123, 416, 417, 419 and their unit rows. Never edit
-- this file once applied; add a newer migration.
--
-- maraudon_purple: map 349, 6 legs, 1513 steps, 135 pull groups, 392 unit rows
START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 117;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 121;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 122;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 123;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 416;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 417;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 419;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 117;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 121;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 122;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 123;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 416;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 417;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'maraudon_purple' AND `leg` = 0 AND `seq` = 419;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('maraudon_purple', 0, 117, 'pull', 0, 736.450, -336.690, -50.760, 5.000, 0, 0, 0, 0, '11791,12217,12216,11790', 'pull group 61 on the way in (was seq 419): the old step-117 point 741.9 -332.0 stands 3.6 yd from its 11790, and marap-r3-2331 and marap-full6-0042 fought it there unplanned'),
('maraudon_purple', 0, 121, 'pull', 0, 679.630, -346.590, -51.940, 7.000, 0, 0, 0, 0, '11790,12216,12217,11791,11792', 'pull group 59 on the way in (was seq 417), before the crossroads ambush: marap-full6-0042 step 121 drew it and group 57 into the ambush fight (tank and mage dead)'),
('maraudon_purple', 0, 122, 'pull', 0, 637.870, -313.860, -51.570, 5.000, 0, 0, 0, 0, '12217,12216,11791,11792', 'pull group 57 on the way in (was seq 416), 15.6 yd from the ambush point: marap-full6-0042 step 121, the tank died on its spot (641.4 -312.8) to its Putridus Trickster'),
('maraudon_purple', 0, 123, 'pull', 0, 656.000, -319.200, -51.861, 5.000, 0, 0, 1, 0, '11792', 'walk through the crossroads as an ambush: the stealthed 11792 of lanes 800547210 / 800547330 fight where they show (marap-r3-2331 step 121: Mxmag killed at 658.9 -320.4)'),
('maraudon_purple', 0, 416, 'move', 0, 637.870, -313.860, -51.570, 0.000, 0, 0, 0, 0, '', 'approach path (group 57 is pulled on the way in at seq 122 since marap-full6-0042)'),
('maraudon_purple', 0, 417, 'move', 0, 679.630, -346.590, -51.940, 0.000, 0, 0, 0, 0, '', 'approach path (group 59 is pulled on the way in at seq 121 since marap-full6-0042)'),
('maraudon_purple', 0, 419, 'move', 0, 736.450, -336.690, -50.760, 0.000, 0, 0, 0, 0, '', 'approach path (group 61 is pulled on the way in at seq 117 since marap-full6-0042)');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('maraudon_purple', 0, 117, 0, 11791, 735.152, -342.541, -50.708, 'pack', ''),
('maraudon_purple', 0, 117, 1, 12217, 727.906, -332.296, -50.789, 'pack', ''),
('maraudon_purple', 0, 117, 2, 12216, 733.493, -333.481, -50.796, 'pack', ''),
('maraudon_purple', 0, 117, 3, 12217, 739.440, -337.971, -50.776, 'pack', ''),
('maraudon_purple', 0, 117, 4, 12216, 744.108, -343.427, -50.764, 'pack', ''),
('maraudon_purple', 0, 117, 5, 11790, 738.584, -330.438, -50.724, 'pack', ''),
('maraudon_purple', 0, 121, 0, 11790, 674.105, -344.019, -51.550, 'pack', ''),
('maraudon_purple', 0, 121, 1, 12216, 678.345, -349.311, -52.244, 'pack', ''),
('maraudon_purple', 0, 121, 2, 12217, 685.664, -345.066, -52.101, 'pack', ''),
('maraudon_purple', 0, 121, 3, 12216, 683.270, -351.368, -52.095, 'pack', ''),
('maraudon_purple', 0, 121, 4, 11791, 691.346, -349.297, -51.168, 'pack', ''),
('maraudon_purple', 0, 121, 5, 11792, 665.035, -340.498, -52.486, 'pack', ''),
('maraudon_purple', 0, 122, 0, 12217, 638.003, -308.511, -51.936, 'pack', ''),
('maraudon_purple', 0, 122, 1, 12216, 638.632, -312.248, -51.987, 'pack', ''),
('maraudon_purple', 0, 122, 2, 11791, 634.602, -314.308, -50.962, 'pack', ''),
('maraudon_purple', 0, 122, 3, 12217, 640.746, -315.845, -51.982, 'pack', ''),
('maraudon_purple', 0, 122, 4, 11791, 637.383, -318.413, -50.984, 'pack', ''),
('maraudon_purple', 0, 122, 5, 11792, 607.021, -380.379, -52.019, 'patrol', 'lane 800547330'),
('maraudon_purple', 0, 123, 0, 11792, 665.035, -340.498, -52.486, 'patrol', 'lane 800547210'),
('maraudon_purple', 0, 123, 1, 11792, 607.021, -380.379, -52.019, 'patrol', 'lane 800547330');
COMMIT;
