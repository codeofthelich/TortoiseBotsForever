-- dire_maul_north: map 429, 5 legs, 181 steps, 73 pull groups, 235 unit rows
--
-- The live run dmn-r13a-0713 (level 58, from global 71, the build that carried round 13) paused at global step 91 (leg 1 seq 24,
-- the Brute 20134835 pulled from S2a 393.25 330.0 5.57) and step 93 (leg 1 seq 26, the Brute 20134821 pulled from S2b 393.3 324.0
-- 8.17): "stand pull: 11441 ... cannot be shot from the stand (it never came into shot (28.5 yd) or sight in 205/228 s [lap
-- 164/183 s])". A GM line-of-sight probe from the stands in the same run saw, from S2a, none of the edge-lane nodes (388.7 305.2 /
-- 417.9 302.0 / 358.6 306.0 / 431.0 301.4, all los=0), and from S2b only 388.7 305.2 (lane 801348350, los=1, 17.9 yd) and none of
-- 381.3 298.2 / 421.1 298.0 / 437.0 297.4 / 437.2 296.0 / 332.0 296.2: the two ramp stands sit below the ledge (z 5.6 and 8.2
-- against its 11.2) and its lip hides the y 296-298 edge, so the stand pulls could never fire. The next pause pulled 20134821
-- plain wherever it walked: the tank ran 69.9 yd to 434.9 267.8 beside group 8's Mastiffs and the party wiped (7 deaths). The fix
-- moves the five stand rows onto points that see the lanes: the Brute 20134835's stand S2b (its lane node 388.7 305.2, 19.2 yd
-- from the lane), and the three other ledge-edge Brutes' stand T 393.333 320.0 9.905, 1.7 yd above S2b and already the seq 32 move
-- point (21.8 / 23.7 / 23.1 yd from lanes 801348210 / 802016150 / 802016170). The hop 393.067 336.0 2.971 -> S2b is complete on
-- the mesh (13.1 yd, 1.09x its 12.0 yd straight line), and S2b -> T is the probed 4.4 yd hop; the global step map does not change
-- (90 = S2b stand, 91 the Brute 20134835, 92 T, 93/95/97 the other Brutes, 98 rest), and no step is added (181).
--   | leg | seq | kind | x y z | comment |
--   | 1 | 23 | move | 393.3 324.0 8.17 | the Brute 20134835's stand: 19.2 yd from its lane, in sight of its node 388.7 305.2 |
--   | 1 | 25 | move | 393.333 320.0 9.905 | the other three Brutes' stand: 21.8 / 23.7 / 23.1 yd from their lanes |
--   | 1 | 27 | move | 393.333 320.0 9.905 | the Brute 20201615's stand |
--   | 1 | 29 | move | 393.333 320.0 9.905 | the Brute 20201617's stand |
--   | 1 | 31 | rest | 393.333 320.0 9.905 | the rest before group 8, on the new stand (same text) |
--
-- Idempotent: five UPDATEs by plan, leg and seq; never edit this file once applied; add a newer migration.

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 393.3, `y` = 324.0, `z` = 8.17,
    `comment` = 'ramp stand for the Brute 20134835: 19.2 yd from its lane 801348350 and in sight of its node 388.7 305.2 (dmn-r13a-0713 LOS); 25.8+ yd from the other edge lanes'
    WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 23;
UPDATE `ai_dungeon_step` SET `x` = 393.333, `y` = 320.0, `z` = 9.905,
    `comment` = 'ramp stand for the three other ledge-edge Brutes, 1.7 yd above the old 393.3 324.0 that saw none of the y 296-298 edge (dmn-r13a-0713): 21.8/23.7/23.1 yd from lanes 801348210/802016150/802016170'
    WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 25;
UPDATE `ai_dungeon_step` SET `x` = 393.333, `y` = 320.0, `z` = 9.905,
    `comment` = 'ramp stand for the Brute 20201615'
    WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 27;
UPDATE `ai_dungeon_step` SET `x` = 393.333, `y` = 320.0, `z` = 9.905,
    `comment` = 'ramp stand for the Brute 20201617'
    WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 29;
UPDATE `ai_dungeon_step` SET `x` = 393.333, `y` = 320.0, `z` = 9.905
    WHERE `plan` = 'dire_maul_north' AND `leg` = 1 AND `seq` = 31;
COMMIT;
