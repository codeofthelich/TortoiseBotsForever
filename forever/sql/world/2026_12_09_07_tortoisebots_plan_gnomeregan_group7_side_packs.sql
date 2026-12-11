-- gnomeregan (map 90), leg 3 thermaplugg_route, TBF #1133 (live runs gnome-1099c and gnome-1083, 2026-12-08, level 32).
--
-- What the live runs showed. At step 155 (pull group 7, the leg's first wall pull) the hunter stood 43 yd EAST of the stand (a ranged
-- back-off from the pack coming up from the west), took attackers there, and the stand-pull hold lifted at t=20 s (by design: the tank
-- goes to a member under attack); the fight moved east. Deaths: the hunter and the rogue to Mechanized Guardian 6234 at -696.8 545.1 and
-- -695.2 545.5, the priest to Dark Iron Agent 6212 at -673.9 539.7, the tank to 6234 at -663.0 531.7. gnome-1083's mage died to 6212 at
-- -669.5 533.4, the same spot.
--
-- The two packs no row owned, beside the stand -711.000 529.000 -281.977:
--   east (below the approach): 6234 20030128 at -672.532 539.306 -285.699 and 6212 20033497 at -677.469 541.743 -285.982, 40.0 / 36.1
--     yd (3D) from the stand and 23.8 / 22.3 yd from the seq 28 approach point -690.000 526.000 -276.400;
--   south (below the stand): 6234 20030335 at -701.913 547.059 -294.699 and 6212 20033459 at -706.772 549.348 -295.519, 23.9 / 24.8
--     yd from the stand and 30.3 / 34.5 yd from the seq 28 point. The patrol 6212 20030341 (lane 800303410) starts its loop at the
--     south pack (node 1 -700.681 547.331 -294.783): it stays unowned, as before.
--
-- Why plan_clearance missed them. Both packs stand on the sloped floor 4-13 yd below the approach, and the helper judges on one storey
-- (z within 8 yd): 20030128 / 20033497 are 9.4 yd below the seq 28 point, 20030335 / 20033459 18.3 yd below it. The Guardian 6234: SmartAI
-- with only Electrified Net 11820 (range 0-20 yd), MovementType 1 (wander 2-3 yd), no flee script, so neither a fleeing nor a kiting
-- Guardian; the fights were the two packs walking up to the party. A run begun "from step 154" also leaves pull group 6 (seq 28 area,
-- -644.95 528.1) alive 20-25 yd east of where the hunter stood: a start artifact, a full run clears it.
--
-- The rows: two stand pulls with kPlanFlagStandPullNoWalk (16785408 = 8192 + the existing 16777216 no-walk bit) and a walk back,
-- inserted right after seq 28 and before the Mobile Alert System 7849 rows (the wall's move/pull, rest, group 7 stand, group 7 pull
-- order is untouched). Seq 29 pulls the east pack at the pack's centre (-675.001 540.525 -285.841, radius 8 holds its two members at
-- 2.7-2.8 yd and no other spawn), held from the seq 28 point. Seq 30 stays on the seq 28 point (-690.000 526.000 -276.400): a point
-- 5 yd along the line toward the south pack (-692.214 529.428 -279.289) came within 18.4 yd of lane 800301430, inside its aggro
-- range, while the seq 28 point is 23.7 yd from it. Seq 31 pulls the south pack from its centre (-704.343 548.204 -295.109, radius
-- 8); seq 32 walks back to the seq 28 point. The flag: a stand pull with no ranged opener, resumed past its cap or out of sight runs
-- as a plain pull from the pack's point (DungeonRunPolicy.h, StandPullPullRow), and the next row is the 7849 approach 140 yd away;
-- its straight line passes pull group 7's pack at 4.8 / 9.7 yd, so the party would pull the wall pack before the rest and the stand.
-- With 16777216 the fallback pauses once and names the unit instead of plain-pulling into the two unowned patrols (lane 800301430
-- passes 0.4 / 0.2 yd from the two packs and lane 800303410 0.4 yd from the south pack), and seq 32 still walks back so a resume
-- pulls from the stand: from there the 7849 way is 25 yd clear of group 7. The old leg 3 rows from seq 29 on (and their unit rows)
-- move to seq + 4, unchanged otherwise; #1099's rows 45/46/47 are now 49/50/51. Leg 3 grows from 48 to 52 rows, the plan from 176 to
-- 180 steps; #1099's three seq-45+ rows stay the same in meaning (pull group 13 from the ramp foot, its balcony 6212 only).
--
-- Applied nowhere yet: the gnome-1099c box was restored and gnomeregan is back to the 176 steps + #1099's overlay.
-- Idempotent: one transaction deletes leg 3's step and unit rows from seq 29 on and writes them again.
-- Never edit this file once applied; add a newer migration.

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'gnomeregan' AND `leg` = 3 AND `seq` >= 29;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'gnomeregan' AND `leg` = 3 AND `seq` >= 29;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('gnomeregan', 3, 29, 'pull', 0, -675.001, 540.525, -285.841, 8.000, 0, 0, 16785408, 0, '6234,6212', 'pack below the group 7 approach, east (TBF #1133); stand pull'),
('gnomeregan', 3, 30, 'move', 0, -690.000, 526.000, -276.400, 0, 0, 0, 0, 0, '', 'south pack approach (back-off stand at the seq 28 point: the party waits here, the pack walks up to it; TBF #1133)'),
('gnomeregan', 3, 31, 'pull', 0, -704.343, 548.204, -295.109, 8.000, 0, 0, 16785408, 0, '6234,6212', 'pack below pull group 7''s stand, south (TBF #1133); stand pull'),
('gnomeregan', 3, 32, 'move', 0, -690.000, 526.000, -276.400, 0, 0, 0, 0, 0, '', 'back to the group 7 approach after the south pack: the stand pull pauses on a fallback, and a resume walks back here before the 7849 approach (TBF #1133)'),
('gnomeregan', 3, 33, 'move', 0, -828.690, 489.572, -303.937, 0, 0, 0, 0, 0, '', 'Mobile Alert System 7849 approach (its own waypoint 5, 98.3 yd from the wall)'),
('gnomeregan', 3, 34, 'pull', 0, -828.690, 489.572, -303.937, 70.000, 0, 0, 8192, 0, '7849', 'Mobile Alert System 7849 (pulled alone before the wall: 10.7 yd from pull group 8)'),
('gnomeregan', 3, 35, 'rest', 0, -828.690, 489.572, -303.937, 0, 0, 0, 1048576, 0, '', 'rest to the full lines before the wall'),
('gnomeregan', 3, 36, 'move', 0, -711.000, 529.000, -281.977, 0, 0, 0, 0, 0, '', 'pull group 7 approach (back-off stand: the party waits here, the pack walks up to it)'),
('gnomeregan', 3, 37, 'pull', 0, -740.750, 541.250, -291.000, 17.100, 0, 0, 8192, 0, '6212,6234', 'pull group 7; stand pull'),
('gnomeregan', 3, 38, 'move', 0, -753.000, 542.000, -290.460, 0, 0, 0, 0, 0, '', 'pull group 8 approach (back-off stand: the party waits here, the pack walks up to it)'),
('gnomeregan', 3, 39, 'pull', 0, -767.030, 564.970, -291.020, 10.000, 0, 0, 8192, 0, '6234,6212', 'pull group 8; stand pull'),
('gnomeregan', 3, 40, 'move', 0, -775.800, 578.000, -290.430, 0, 0, 0, 0, 0, '', 'pull group 9 approach (back-off stand: the party waits here, the pack walks up to it)'),
('gnomeregan', 3, 41, 'pull', 0, -769.450, 599.020, -290.980, 14.500, 0, 0, 8192, 0, '6212', 'pull group 9; stand pull'),
('gnomeregan', 3, 42, 'move', 0, -768.000, 606.000, -293.578, 0, 0, 0, 0, 0, '', 'pull group 10 approach (back-off stand: the party waits here, the pack walks up to it)'),
('gnomeregan', 3, 43, 'pull', 0, -762.840, 625.100, -299.980, 10.000, 0, 0, 8192, 0, '6232', 'pull group 10; stand pull'),
('gnomeregan', 3, 44, 'wait_clear', 0, -762.840, 625.100, -299.980, 12.000, 0, 0, 0, 0, '', 'previous pack clear before the next stand (a 6232 left behind joined pull group 11)'),
('gnomeregan', 3, 45, 'move', 0, -769.000, 617.000, -296.085, 0, 0, 0, 0, 0, '', 'pull group 11 approach (back-off stand: the party waits here, the pack walks up to it)'),
('gnomeregan', 3, 46, 'pull', 0, -758.870, 640.620, -304.040, 10.000, 0, 0, 8192, 0, '6234', 'pull group 11; stand pull'),
('gnomeregan', 3, 47, 'move', 0, -761.000, 631.000, -299.949, 0, 0, 0, 0, 0, '', 'pull group 12 approach (back-off stand: the party waits here, the pack walks up to it)'),
('gnomeregan', 3, 48, 'pull', 0, -753.840, 656.440, -308.980, 11.600, 0, 0, 8192, 0, '6234,6212', 'pull group 12; stand pull'),
('gnomeregan', 3, 49, 'move', 0, -746.673, 687.336, -317.482, 0, 0, 0, 0, 0, '', 'pull group 13 approach (back-off stand at the ramp foot, 25 yd short of the pack: the party waits here, the pack walks up to it; TBF #1094)'),
('gnomeregan', 3, 50, 'pull', 0, -733.416, 710.876, -317.977, 10.000, 0, 0, 8192, 0, '6212', 'pull group 13; stand pull'),
('gnomeregan', 3, 51, 'pull', 0, -691.750, 720.440, -317.980, 10.000, 0, 0, 0, 0, '6234', 'pull group 14');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('gnomeregan', 3, 29, 0, 6234, -672.532, 539.306, -285.699, 'pack', ''),
('gnomeregan', 3, 29, 1, 6212, -677.469, 541.743, -285.982, 'pack', ''),
('gnomeregan', 3, 31, 0, 6234, -701.913, 547.059, -294.699, 'pack', ''),
('gnomeregan', 3, 31, 1, 6212, -706.772, 549.348, -295.519, 'pack', ''),
('gnomeregan', 3, 34, 0, 7849, -772.734, 555.942, -291.118, 'patrol', ''),
('gnomeregan', 3, 37, 0, 6212, -746.574, 542.956, -290.977, 'pack', ''),
('gnomeregan', 3, 37, 1, 6234, -741.779, 541.255, -290.977, 'pack', ''),
('gnomeregan', 3, 37, 2, 6234, -733.908, 539.547, -291.060, 'pack', ''),
('gnomeregan', 3, 39, 0, 6234, -765.398, 561.056, -290.977, 'pack', ''),
('gnomeregan', 3, 39, 1, 6212, -768.671, 568.882, -291.060, 'pack', ''),
('gnomeregan', 3, 41, 0, 6212, -766.203, 600.453, -290.977, 'pack', ''),
('gnomeregan', 3, 41, 1, 6212, -771.775, 601.896, -290.977, 'pack', ''),
('gnomeregan', 3, 41, 2, 6212, -770.363, 594.709, -290.977, 'pack', ''),
('gnomeregan', 3, 43, 0, 6232, -762.838, 625.098, -299.977, 'pack', ''),
('gnomeregan', 3, 46, 0, 6234, -758.873, 640.617, -304.039, 'pack', ''),
('gnomeregan', 3, 48, 0, 6234, -753.224, 655.041, -308.977, 'pack', ''),
('gnomeregan', 3, 48, 1, 6212, -754.458, 657.834, -308.977, 'pack', ''),
('gnomeregan', 3, 50, 0, 6212, -731.227, 710.280, -317.977, 'pack', ''),
('gnomeregan', 3, 50, 1, 6212, -733.927, 709.049, -317.977, 'pack', ''),
('gnomeregan', 3, 50, 2, 6212, -735.093, 713.300, -317.977, 'pack', ''),
('gnomeregan', 3, 51, 0, 6234, -687.447, 719.957, -317.977, 'pack', ''),
('gnomeregan', 3, 51, 1, 6234, -696.054, 720.927, -317.977, 'pack', '');
COMMIT;
