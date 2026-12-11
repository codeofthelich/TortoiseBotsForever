-- gnomeregan (map 90), leg 3, TBF #1517 (live run gnome-full-1517, 2026-12-09, level 34, AutoCc=0 StandPullPreCc=0 StallGuards=1).
--
-- The live run: steps 151 and 153 (the east and south packs beside pull group 7's stand) are 16785408 stand pulls held from the seq 28
-- point, and both paused with "stand pull: 6234 ... 20.1 yd, 6212 ... 19.9 yd cannot be shot from the stand (... out of the 28.5 yd shot
-- or out of sight)", the event `stand-pull-no-los` naming 6212 at 19.5 yd; the two packs stand 9-19 yd below the stand on the slope. After
-- each `.bot run resume` the plain pull from the pack's point cleared it with no death (kills 3 and 6, party minimum 61 % and 40 %), and
-- seq 30 and 32 walked the party back to the stand. A stand pull without the NoWalk bit runs as a plain pull when the stand cannot see
-- the unit, which is exactly what those two resumes did, and the walk-back rows keep the 7849 approach off group 7's pack (the reason the
-- bit was added).
--
-- Idempotent: one UPDATE of the two rows (flags and comment; seq numbers, points, radii and entries stay), guarded by the old flag.
-- Never edit this file once applied; add a newer migration.

UPDATE `ai_dungeon_step` SET `flags` = 8192,
`comment` = CONCAT(`comment`, ' (plain pull when the stand cannot see it: gnome-full-1517)')
WHERE `plan` = 'gnomeregan' AND `leg` = 3 AND `seq` IN (29, 31) AND `flags` = 16785408;
