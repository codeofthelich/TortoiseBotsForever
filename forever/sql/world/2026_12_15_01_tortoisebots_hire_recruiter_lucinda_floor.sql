-- Recruiter Lucinda (Sepulcher inn) stood over the stairwell beside Innkeeper Bates: no upper floor under her spawn, so
-- the client drew her on the floor below while the server kept her 21 yd up, and right-click gossip was refused as out
-- of reach. Move her onto the inn floor (checked against the navmesh), 2.5 yd from the innkeeper.
UPDATE `creature` SET `position_x` = 509.4, `position_y` = 1634.5, `position_z` = 126.3 WHERE `guid` = 4000021 AND `id` = 1000016;
