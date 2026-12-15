-- Dire Maul West (dire_maul_west), leg 0, after the dmw-full4-1450 run (2026-12-11, level 58, AutoCc=0 StandPullPreCc=0 StallGuards=1):
-- seq 110 (pull group 21) stood the party at 106.4 513.195 between the two packs and 0.8-2.2 yd from the inner Spectre ring's
-- lanes; the tank was at 39 % health 7 s in and dead at 21 s, the fight grew from three units to five (a second Sorcerer 11470
-- and group 20's Skeletal Highborne 11476) and the mage died to a third Sorcerer 16 yd off the leg-2 pack. dmw-full4-0856
-- wiped at the same stand with group 20 pulled first, and 2026_12_10_38 only swapped the order. Both stands move east of the
-- x 104 corridor: group 21 to 117.0 513.0 (24.8-29.0 yd from its units, 29.6 yd or more from group 20's nearest, 54 yd from
-- the leg-2 pack) and group 20 to 118.5 490.0, group 21's spot once it is dead (22.3-26.5 yd from group 20's units).
-- Idempotent: keyed by (plan, leg, seq, kind[, entries]) with literal values; never edit this file once applied; add a newer migration.

-- dire_maul_west: map 429, 6 legs, 497 steps, 89 pull groups, 272 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = 117.000, `y` = 513.000, `z` = 29.000, `comment` = 'pull group 21 stand (east of the x 104 corridor: 29.6 yd or more from group 20, 54 yd from the leg-2 pack; dmw-full4-1450)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 109 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `comment` = 'pull group 21; stand pull from seq 109' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 110 AND `kind` = 'pull' AND `entries` = '11469,14398,11470';
UPDATE `ai_dungeon_step` SET `x` = 118.500, `y` = 490.000, `z` = 28.700, `comment` = 'pull group 20 stand (group 21''s spot, 22.3-26.5 yd east of group 20; dmw-full4-1450)' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 111 AND `kind` = 'move';
UPDATE `ai_dungeon_step` SET `comment` = 'pull group 20; stand pull from seq 111' WHERE `plan` = 'dire_maul_west' AND `leg` = 0 AND `seq` = 112 AND `kind` = 'pull' AND `entries` = '11477,11469,11470,11476,14398';
COMMIT;
