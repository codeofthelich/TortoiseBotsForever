-- Dire Maul West (dire_maul_west), leg 0, upper-room stand clearance after the round-8 review (2026-12-11):
-- the round-8 seq 109 stand (117.0 513.0) sat 0.9 / 1.9 / 2.1 / 1.6 yd from the gallery patrol lanes 800843110, 800843200,
-- 800843220 and 803001490, and the seq 111 stand (118.5 490.0) 0.5-1.3 yd from the same four and 15.1 yd from the friendly
-- Shen'dralar Wisp 14361 20300876. plan_clearance's own lane and distance code over a 0.5 yd grid on the hall floor (z 28.6)
-- finds no point that is 25 yd from group 20 (x 92-96) and every lane and still in the tank's shot of group 21 (x 116-122):
-- the two packs stand 20.7 yd apart with only the x 103-109 lane bundle between them, so their 25 yd circles meet on the lanes.
-- Both stands move into the open hall west of the packs, where every lane is 25 yd off: seq 109 to 76.5 464.0 (the closest
-- such point to the group-21 pull point, 49.4 yd; 26.2 yd from lane 803001520, 26.3 yd from group 20's 11470 20084307) and
-- seq 111 to 70.0 487.5 (22.5-26.8 yd from group 20's units, 33.5 yd from every lane, 33.6 yd from 14361 20300876). Group 21's
-- units are out of the tank's shot from the new seq 109 stand, so that row falls back to a plain pull and the straight walk
-- from seq 108 passes group 20 (1.0-6.0 yd): the upper hall's two packs have to be split before this row can be a stand pull.
-- Idempotent: keyed by (plan, leg, seq, kind) with literal values; never edit this file once applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 497 steps, 89 pull groups, 272 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 76.500, `y` = 464.000, `z` = 28.600, `comment` = 'pull group 21 stand (west of group 20: 26.2 yd from lane 803001520, 26.3 yd from group 20; the pull is 49.4 yd)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 109 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `x` = 70.000, `y` = 487.500, `z` = 28.600, `comment` = 'pull group 20 stand (22.5-26.8 yd from group 20, 33.5 yd from every lane, 33.6 yd from 14361 20300876)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 111 AND `kind` = 'move';
COMMIT;
