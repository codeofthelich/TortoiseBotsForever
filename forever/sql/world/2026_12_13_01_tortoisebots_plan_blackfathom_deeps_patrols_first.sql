-- blackfathom_deeps: map 48, 7 legs, 381 steps, 143 pull groups, 198 unit rows, 8 way-back rows
--
-- bfd-full10-1852 (2026-12-12, level 26, from step 0): step 164 (leg 2 seq 55, the move -504.0 -21.33 -43.7) noted "pulling
-- 4807", then "kill 4798 first": the tank died to Blackfathom Myrmidon 4807 at -508.8 -41.4 -42.2 after about 2 min, the four
-- others ended at 7 % health with no kill. The walk from the seq 52 point to the seq 59 point passes 11.6-17.8 yd (2D) from the
-- 4807 at -511.079 -33.157 before group 14 (seq 63) is pulled; bfd-full9-1646 fought on the same walk (step 166) and was lucky.
--
-- plan_clearance put the seq 51 point (-490.667 0 -45.645) 13.8 yd from lane 800262860 and 24.1 yd from lane 800261530, both
-- alive until the leg pulled their 4798 patrollers at seq 74 and 76, so a stand there stood inside both patrols. The two
-- patrols are pulled on the way in now: leg 2 seq 34 and 37, the rows nearest their spawns (21.6 and 15.9 yd), as ambush pulls
-- whose radii (22 and 17) cover those spawns, so each row waits for its patroller. Group 20 is a stand pull from the seq 51
-- point (29.1 yd from it; group 21's 4805 stands 25.6 yd from that point) and group 14 a stand pull from the old seq 52 point
-- (-502.400 -12.800 -45.298), 22.1 yd from its nearest 4807. No row is added or removed: the four old pull rows (seq 63 group
-- 14, seq 69 group 20, seq 74 pairwise lane 800262860, seq 77 lane 800261530) become plain moves at their own points.
--
-- Idempotent: every row keyed by (plan, leg, seq) with literal values, unit rows deleted and written again; never edit this
-- file once applied; add a newer migration.

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -597.333, `y` = 42.667, `z` = -52.764, `radius` = 22.000, `item` = 0, `param` = 0, `flags` = 1, `timeout_s` = 0, `entries` = '4798', `comment` = 'pull the 4798 on lane 800261530 at its spawn, on the way in; it crossed the seq 51 stand 24.1 yd off (bfd-full10-1852 step 164)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 34 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -561.867, `y` = 12.800, `z` = -46.898, `radius` = 17.000, `item` = 0, `param` = 0, `flags` = 1, `timeout_s` = 0, `entries` = '4798', `comment` = 'pull the 4798 on lane 800262860 at its spawn, on the way in; it crossed the seq 51 stand 13.8 yd off (bfd-full10-1852 step 164)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 37 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -518.230, `y` = -9.480, `z` = -43.150, `radius` = 7.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '4805', `comment` = 'pull group 20: stand pull from the seq 51 point, 29.1 yd off; group 21 stands 25.6 yd from that point (bfd-full10-1852 step 164)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 52 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -502.400, `y` = -12.800, `z` = -45.298, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'stand for pull group 14, 22.1 yd from its nearest 4807; the old seq 52 path point', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 53 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'pull', `entry` = 0, `x` = -511.940, `y` = -46.270, `z` = -42.110, `radius` = 14.000, `item` = 0, `param` = 0, `flags` = 8192, `timeout_s` = 0, `entries` = '4807,4799,4805', `comment` = 'pull group 14: stand pull from the seq 53 point, 22.1 yd off; LOS from seq 52 to group 14 unverified (rise at seq 53/54): live check probes it', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 54 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -511.940, `y` = -46.270, `z` = -42.110, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path (group 14 was stand-pulled at seq 54)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 63 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -518.230, `y` = -9.480, `z` = -43.150, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path (group 20 was stand-pulled at seq 52)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 69 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -562.740, `y` = -3.070, `z` = -45.330, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path (the lane 800262860 4798 was pulled at seq 37)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 74 AND `kind` = 'pull';
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -612.370, `y` = 27.200, `z` = -51.740, `radius` = 0.000, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'approach path (the lane 800261530 4798 was pulled at seq 34)', `door` = 0 WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 77 AND `kind` = 'pull';
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 34;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 37;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 52;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 54;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 63;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 69;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 74;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'blackfathom_deeps' AND `leg` = 2 AND `seq` = 77;
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('blackfathom_deeps', 2, 34, 0, 4798, -612.367, 27.198, -51.743, 'pack', ''),
('blackfathom_deeps', 2, 37, 0, 4798, -562.737, -3.066, -45.330, 'pack', ''),
('blackfathom_deeps', 2, 52, 0, 4805, -518.229, -9.478, -43.151, 'pack', ''),
('blackfathom_deeps', 2, 54, 0, 4807, -505.342, -53.053, -42.054, 'pack', ''),
('blackfathom_deeps', 2, 54, 1, 4807, -511.079, -33.157, -42.994, 'pack', ''),
('blackfathom_deeps', 2, 54, 2, 4799, -514.260, -45.309, -42.152, 'pack', ''),
('blackfathom_deeps', 2, 54, 3, 4807, -509.989, -58.549, -41.819, 'pack', ''),
('blackfathom_deeps', 2, 54, 4, 4805, -519.014, -41.267, -41.528, 'pack', '');
COMMIT;
