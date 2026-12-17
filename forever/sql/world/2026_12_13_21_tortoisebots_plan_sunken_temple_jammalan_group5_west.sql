-- sunken_temple (map 109), leg 3 Jammal'an room after 2026_12_13_17 and 2026_12_13_11 (2026-12-13, level 54, AutoCc=0,
-- StandPullPreCc=0, StallGuards=1, DungeonRunLosPull=1, steps 2880-3082): both copies cleared the room up to the group 5
-- stand, but there the mage's Polymorph put the High Priest 5273 on its spawn (cc_priority), the tank was let go on the
-- stand's attackers and the fight tether walked the healer into the room; 5273 and 5269 flee for help at 15 % (SmartAI
-- action 25) with CreatureFamilyFleeAssistanceRadius = 30, so the fleer ran to whichever live pack was within 30 yd of
-- where it died (group 7 west in one copy, groups 2+3 in the other): one copy lost the mage, tank and healer, the other
-- its tank. From the old stand (-480 -62) the nearest live non-group-4/5 units are groups 2+3 at 31.1 yd and group 7
-- west at 32.9: 1-3 yd of margin. The new stand (-486 -62) is 6.0 yd further west on floor the party already stood on
-- (k2 bots at -491.5 -63.3 and -497 -62 in the group 6 fight): groups 2+3 37.0 (was 31.1), group 7 35.7 (was 32.9),
-- own pack 29.1 (5271) and 30.5 (5273) (was 23.9 and 25.6). With DungeonRunLosPull=1 the party steps out of the casting
-- High Priest's sight near the stand, so it walks west and reaches 15 % west of x -475, and no live pack is inside its
-- 30 yd reach (both packs hold a fleer, so no kill order removes the risk).
-- Only leg 3 seq 1126 changes; no seq, step or unit row is added or removed.
-- Idempotent: every statement writes fixed values. Never edit this file once applied; add a newer migration.
-- sunken_temple: map 109, 8 legs, 4328 steps, 91 pull groups, 342 unit rows

START TRANSACTION;
UPDATE `ai_dungeon_step` SET `kind` = 'move', `entry` = 0, `x` = -486.000, `y` = -62.000, `z` = -90.730, `radius` = 0, `item` = 0, `param` = 0, `flags` = 0, `timeout_s` = 0, `entries` = '', `comment` = 'pull group 5 stand (6 yd west of r8: 35+ yd from groups 2+3 and 7, the High Priest''s flee reach)'
    WHERE `plan` = 'sunken_temple' AND `leg` = 3 AND `seq` = 1126;
COMMIT;
