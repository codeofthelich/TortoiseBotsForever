-- The rear follow slots at the core landing overlap exit spawn 37.
-- Start on the first Impaan stand. Keep seq 1 and every checkpoint number intact.
UPDATE `ai_dungeon_step`
SET `x` = 3372.760, `y` = 3810.514, `z` = 308.379, `comment` = 'Entrance regroup clear of exit'
WHERE `plan` = 'blackmaw_hold' AND `leg` = 0 AND `seq` = 0;
