-- Stratholme (live side) leg 0: Timmy the Cruel's row may be waived (he is summoned by the crimson camp and leaves no corpse).
--
-- The run strat-r7b-0717 (2026-12-12, level 58, from global step 109, 0 deaths) showed Timmy the Cruel (10808) summoned rather
-- than spawned: the Crimson Guardsman spawn 20054070 (10418, 3664.29 -3157.06 128.357) is unit index 1 of the pull at leg 0
-- seq 142, and ForeverCore's Timmy script summons him on that guardsman's death at exactly 3614.7 -3187.64 131.406 (he has no
-- spawn row on map 329) and unsummons him when he dies, so he leaves no corpse.
-- The party fought him at step 146/147 (engaged 10808, 0% victim, party minimum 85%) and killed him; at his own row, seq 155,
-- there was then nothing to find: "not found: not alive or dead within 30 yd ... for 180 s; he has no spawn row on this map",
-- and the row's kPlanFlagNoSkip paused the run twice.
-- Without NoSkip the runtime waives an absent boss after his wait ("skipped, not cleared (he is not in the instance after his
-- wait)"), while a Timmy still alive at his spot is pulled by the row as before; the loader cannot set NoSkip back, because no
-- door, object or use_on row follows seq 155 before the next pull or boss of leg 0.
--
-- Idempotent: one UPDATE by plan, leg and seq; never edit this file once applied; add a newer migration.

-- stratholme_live: map 329, 3 legs, 255 steps, 57 pull groups, 221 unit rows
START TRANSACTION;
UPDATE `ai_dungeon_step` SET `flags` = 0, `timeout_s` = 30,
`comment` = 'Timmy the Cruel: summoned by the death of Crimson Guardsman 20054070 (row 142) and gone without a corpse when he dies; waived when absent after 30 s, pulled when alive at his spot (strat-r7b-0717)'
WHERE `plan` = 'stratholme_live' AND `leg` = 0 AND `seq` = 155;
COMMIT;
