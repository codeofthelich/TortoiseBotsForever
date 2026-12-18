-- blackfathom_deeps r18 after bfd-full1-0931 (2026-12-15, level 26, plan done 388/388, 0 deaths, 0 wipes, 3 pauses: not a pass).
-- Pause 2 (global step 289 = leg 4 seq 16, stand pull of group 4): "patroller 4810 never came into shot (28.5 yd) after 164 s";
-- the watcher read it at 21.2 yd "out of sight". The tank stood on the stand -743.5 -52.0 at z -33.0 (pos.log 10:24-10:27), the
-- dip the r14 comment warns of: bfd-probe-4810-1600 read that point with a floating GM eye (no ground snap) at z -28.4/-31.5 only.
-- Probe point C5 -744.0 -58.2 saw all four lane points (L0-L3) and group 0 at BOTH heights and has the wanderer out of sight; its
-- only drawback (19.4-19.6 yd from group 0) is gone at seq 15, after group 0 died at seq 14. So seq 15 (the plain move the stand
-- pull takes) goes to C5, 10.3 yd from the patroller's turn point -754.31 -58.17; seq 13 (group 0's stand) stays.
-- Pause 3 (after the resume of pause 2): "resume would walk into a live pack at -733.6 -65.0 -36.1 (step 281, held by entry 4812
-- at 18.0 yd)". Seq 7 and 8 are the leftovers of the old Deep Pool Threshfin pull (now left alone): a walk to the pool edge 9.6 yd
-- from group 5 and 17.9 yd from the never-pulled 4812 pair 20026324/20027398, and back. Both now stay on the north ledge
-- -707.733 -35.2 -29.831 like seq 0-6 (46 yd from that pair). Same in bfd-s14-1456 pause 2.
-- Idempotent: UPDATEs with fixed values; never edit this file once applied; add a newer migration.
-- blackfathom_deeps: map 48, 7 legs, 388 steps, 142 pull groups, 196 unit rows (no step or unit row added or removed)
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `x` = -707.733, `y` = -35.200, `z` = -29.831,
  `comment` = 'stay on the north ledge: the old walk to the pool edge -733.6 -65.0 sat 18 yd from the unpulled 4812 pair and held every resume (bfd-full1-0931 pause 3)'
  WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 7;
UPDATE `ai_dungeon_step` SET `x` = -707.733, `y` = -35.200, `z` = -29.831,
  `comment` = 'Deep Pool Threshfin left alone (pool floor, out of reach from the surface; bfd-full4-0215): no walk to the pool edge, stay on the north ledge (bfd-full1-0931)'
  WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 8;
UPDATE `ai_dungeon_step` SET `x` = -744.000, `y` = -58.200, `z` = -29.900,
  `comment` = 'group 4 stand on probe point C5 (all lane points in sight at both heights; group 0 is dead): the tank sank to z -33 at -743.5 -52.0 and never saw the patroller (bfd-full1-0931)'
  WHERE `plan` = 'blackfathom_deeps' AND `leg` = 4 AND `seq` = 15;
COMMIT;
