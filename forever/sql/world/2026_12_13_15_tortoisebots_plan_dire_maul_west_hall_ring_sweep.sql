-- Dire Maul West (dire_maul_west) leg 1 after the r2 segment run dmw-r2s2-1306 (level 60, AutoCc=0 StandPullPreCc=0
-- StallGuards=1 LosPull=1, steps 137-280). Global step = 0-based row index over (leg, seq) of the plan before this file (595
-- rows). Step 210 = (1,12) group 0's stand pull, 211 = (1,13) the walk to 67.0 522.933 -3.429, 212 = (1,14) the plain pull of
-- group 1 at 66.79 549.67 -4.39 (units 11472 x2 / 11475 / 11471 = spawns 20300075-78). At step 212, still in the rest before
-- the pull, the party was attacked: the hold listed FIVE Eldreth Spectres 11473 plus group 1, and the mage (69.6 533.5), the
-- tank (70.1 546.5), the rogue and the hunter (70.4 525.8) died; two resumes wiped the area twice more (18 deaths, 2 wipes, 3
-- pauses "wipe loop at leg revanchion, step 213"). Six Eldreth Spectres 20300213-20300218 walk one shared ring through the
-- lower-hall floor (z -4.4), each on its own 6-node path 803002130/40/50/60/70/80 started at a different corner:
-- (-70.5 463) -> (-70.5 532.4) -> (116.3 532.2) -> (115.6 568.3) -> (-101.6 570.2) -> (-103.5 463.2), 649.5 yd a lap,
-- west->east along y 532.2. The (1,13) rest point is 9.3 yd from that south side and group 1 sits between the y 532 and
-- y 569 sides; the plan only killed the ring at (2,44), (2,112) and (3,19), all after step 212, so the whole ring was alive
-- at leg 1 (dmw-r1s2-0756 passed only because none came by).
-- Leg 1 now camps at C = 95.594 509.64 -4.396, group 0's Spirit spawn (group 0 is dead at (1,12)), 36.9 yd from the nearest
-- living pack (group 3's Spirit 20300082) and 40.6 yd from group 1's Phantasm, and stand-pulls each Spectre from
-- P = 95.615 532.214 -4.395, the nearest point of the ring's south side to C (22.6 yd off, 14.4 yd from 20300082, beyond the
-- 10 yd assist radius). A stand pull lists its patroller within the row's radius + 60 yd of the row's point and pulls when it
-- comes within 28.5 yd of the stand, so a point on the ring is what makes each row read its own Spectre. C x 95.594 < 103.33
-- keeps the whole ring (x -103.5..116.4) inside the creature-update cells (the leg-0 gallery camp rule).
-- Old -> new seq (leg 1): 13->29, 14->30, 15->31; the new 13-28 (the camp, six stand pulls and their rests) come first.
-- Global steps: 211-226 are the new (1,13)-(1,28); the old 211/212/213 are now 227/228/229; every later step shifts +16.
-- Idempotent: leg 1 seq >= 13 is deleted and written again in one transaction; never edit this file once applied; add a newer
-- migration.

-- dire_maul_west: map 429, 6 legs, 611 steps, 113 pull groups, 300 unit rows

START TRANSACTION;
DELETE FROM `ai_dungeon_step_unit` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` >= 13;
DELETE FROM `ai_dungeon_step` WHERE `plan` = 'dire_maul_west' AND `leg` = 1 AND `seq` >= 13;
INSERT INTO `ai_dungeon_step` (`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, `timeout_s`, `entries`, `comment`) VALUES
('dire_maul_west', 1, 13, 'rest', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 1048576, 0, '', 'rest at the hall Spectre camp after group 0 (dmw-r2s2-1306)'),
('dire_maul_west', 1, 14, 'move', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 0, 0, '', 'hall Spectre camp: group 0''s spot, 22.6 yd off the ring''s south side, every living pack 36.9 yd or more; x < 103.33 keeps the ring updating'),
('dire_maul_west', 1, 15, 'pull', 0, 95.615, 532.214, -4.395, 5.5, 0, 25, 8192, 0, '11473', 'Eldreth Spectre 20300217 (hall ring lane 803002170), stand pull from the hall camp; centred where the ring passes the camp, 22.6 yd off (the ring walked into the step-212 rest: dmw-r2s2-1306)'),
('dire_maul_west', 1, 16, 'move', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 0, 0, '', 'hall Spectre camp'),
('dire_maul_west', 1, 17, 'pull', 0, 95.615, 532.214, -4.395, 5.5, 0, 25, 8192, 0, '11473', 'Eldreth Spectre 20300216 (hall ring lane 803002160), stand pull from the hall camp; centred where the ring passes the camp, 22.6 yd off (the ring walked into the step-212 rest: dmw-r2s2-1306)'),
('dire_maul_west', 1, 18, 'rest', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 1048576, 0, '', 'rest to the full lines at the hall Spectre camp'),
('dire_maul_west', 1, 19, 'move', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 0, 0, '', 'hall Spectre camp'),
('dire_maul_west', 1, 20, 'pull', 0, 95.615, 532.214, -4.395, 5.5, 0, 25, 8192, 0, '11473', 'Eldreth Spectre 20300215 (hall ring lane 803002150), stand pull from the hall camp; centred where the ring passes the camp, 22.6 yd off (the ring walked into the step-212 rest: dmw-r2s2-1306)'),
('dire_maul_west', 1, 21, 'move', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 0, 0, '', 'hall Spectre camp'),
('dire_maul_west', 1, 22, 'pull', 0, 95.615, 532.214, -4.395, 5.5, 0, 25, 8192, 0, '11473', 'Eldreth Spectre 20300214 (hall ring lane 803002140), stand pull from the hall camp; centred where the ring passes the camp, 22.6 yd off (the ring walked into the step-212 rest: dmw-r2s2-1306)'),
('dire_maul_west', 1, 23, 'rest', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 1048576, 0, '', 'rest to the full lines at the hall Spectre camp'),
('dire_maul_west', 1, 24, 'move', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 0, 0, '', 'hall Spectre camp'),
('dire_maul_west', 1, 25, 'pull', 0, 95.615, 532.214, -4.395, 5.5, 0, 25, 8192, 0, '11473', 'Eldreth Spectre 20300213 (hall ring lane 803002130), stand pull from the hall camp; centred where the ring passes the camp, 22.6 yd off (the ring walked into the step-212 rest: dmw-r2s2-1306)'),
('dire_maul_west', 1, 26, 'move', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 0, 0, '', 'hall Spectre camp'),
('dire_maul_west', 1, 27, 'pull', 0, 95.615, 532.214, -4.395, 5.5, 0, 25, 8192, 0, '11473', 'Eldreth Spectre 20300218 (hall ring lane 803002180), stand pull from the hall camp; centred where the ring passes the camp, 22.6 yd off (the ring walked into the step-212 rest: dmw-r2s2-1306)'),
('dire_maul_west', 1, 28, 'rest', 0, 95.594, 509.64, -4.396, 0.0, 0, 0, 1048576, 0, '', 'rest to the full lines before pull group 1 (every hall-ring Spectre is dead)'),
('dire_maul_west', 1, 29, 'move', 0, 67.0, 522.933, -3.429, 0.0, 0, 0, 0, 0, '', 'pull group 1 approach'),
('dire_maul_west', 1, 30, 'pull', 0, 66.79, 549.67, -4.39, 18.2, 0, 0, 0, 0, '11472,11471,11475', 'pull group 1'),
('dire_maul_west', 1, 31, 'move', 0, 67.0, 522.933, -3.429, 0.0, 0, 0, 0, 0, '', 'back to the corridor (clear of the leg-3 Phantasm)');
INSERT INTO `ai_dungeon_step_unit` (`plan`, `leg`, `seq`, `idx`, `entry`, `x`, `y`, `z`, `role`, `comment`) VALUES
('dire_maul_west', 1, 15, 0, 11473, 116.42, 531.902, -4.396, 'patrol', ''),
('dire_maul_west', 1, 17, 0, 11473, 115.773, 567.992, -4.395, 'patrol', ''),
('dire_maul_west', 1, 20, 0, 11473, -101.388, 570.068, -4.395, 'patrol', ''),
('dire_maul_west', 1, 22, 0, 11473, -103.251, 463.166, -4.397, 'patrol', ''),
('dire_maul_west', 1, 25, 0, 11473, -70.353, 462.695, -4.4, 'patrol', ''),
('dire_maul_west', 1, 27, 0, 11473, -70.303, 532.076, -4.397, 'patrol', ''),
('dire_maul_west', 1, 30, 0, 11472, 71.815, 549.049, -4.395, 'pack', ''),
('dire_maul_west', 1, 30, 1, 11472, 60.184, 548.875, -4.395, 'pack', ''),
('dire_maul_west', 1, 30, 2, 11475, 66.916, 538.415, -4.395, 'pack', ''),
('dire_maul_west', 1, 30, 3, 11471, 68.263, 562.322, -4.391, 'pack', '');
COMMIT;
