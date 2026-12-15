-- Maraudon (orange) plan, leg 0 seq 33 after live run maro-rest25-1715 (issue #946, 2026-12-10): the larva's wait timeout only.
-- The loader refused the row at every start of that run: "ai_dungeon_step: plan 'maraudon_orange' leg 0 seq 33 (wait_clear)
--   skipped (BadTimeout)". 2026_12_06_05 raised the wait to 750 s, and ai/playerbot/DungeonPlanPolicy.h kPlanMaxTimeoutS is 600
--   (NormalizePlanStep: a non-hold row over it is refused, BadTimeout): the plan loads 943 of its 944 rows and the larva's wait
--   has not run wherever 2026_12_06_05 or a later leg 0 file was applied. In maro-rest25 the Spewed Larva 13533 was out on its
--   lap ("#15 step step=32 unit=13533 arrived", "#16 step step=33 pack cleared" one second later), no wait held, and it joined the
--   fights from step 34 to 42 ("engaged 13533 1-26% victim fled", 14 times) and paused the run twice at step index 40 ("5 fight
--   ends kill nothing; engaged 13533 21% victim fled ... 50.2 yd away").
-- 600 s is about two and a half laps of its 617 yd lap at 2.5 yd/s (2.4 laps); at the timeout with the larva alive the run still
--   pauses, and the row now loads.
-- maraudon_orange: map 349, 7 legs, 944 steps, 143 pull groups, 402 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `timeout_s` = 600, `comment` = 'wait for the larva patroller (path 800541270): its stand pull goes out within a loop (straggler pull off); the wait holds up to about two and a half laps (617 yd lap, 600 s) for a larva that walked off' WHERE `plan` = 'maraudon_orange' AND `leg` = 0 AND `seq` = 33 AND `kind` = 'wait_clear';
COMMIT;
