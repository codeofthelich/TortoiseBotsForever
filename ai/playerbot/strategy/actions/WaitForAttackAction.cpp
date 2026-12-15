
#include "playerbot/playerbot.h"
#include "WaitForAttackAction.h"
#include "playerbot/strategy/generic/CombatStrategy.h"

namespace ai
{
    // dmn-r9c: defined in ReachTargetActions.cpp (the stand-pull leash glue).
    bool StandPullSafeDistanceWalkOffFor(PlayerbotAI* ai, Player* bot);
}

using namespace ai;

bool WaitForAttackKeepSafeDistanceAction::Execute(Event& event)
{
    // dmn-r9c: the trigger's guard, rechecked live: a walk queued before the leash's hold took effect is dropped here.
    if (StandPullSafeDistanceWalkOffFor(ai, bot))
        return false;
    // dmn-r10: the walk is the SafeDistance source of the stand-leash policy (held in the window, kept at the stand after it).
    LeashSourceScope const leashScope(*this, StandLeashSource::SafeDistance);

    Unit* target = AI_VALUE(Unit*, "current target");

    if (target && !target->IsStopped() && target->GetVictim() && target->GetVictim()->IsStopped())
        target = target->GetVictim();


    if (target && target->IsAlive())
    {
        const float safeDistance = std::max(float(((target)->GetMeleeRange(bot) + 0.0f) + ATTACK_DISTANCE), WaitForAttackStrategy::GetSafeDistance());
        const float safeDistanceThreshold = WaitForAttackStrategy::GetSafeDistanceThreshold();

        // Find the best point around the target.
        const WorldPosition bestPoint = GetBestPoint(target, (safeDistance - safeDistanceThreshold), safeDistance);
        if (bestPoint)
        {
            // Move to the best point
            return MoveTo(bestPoint.GetMapId(), bestPoint.getX(), bestPoint.getY(), bestPoint.getZ(), false, false, false, true);
        }
    }

    return false;
}

const ai::WorldPosition WaitForAttackKeepSafeDistanceAction::GetBestPoint(Unit* target, float minDistance, float maxDistance) const
{
    const Map* map = target->GetMap();
    const WorldPosition botPosition(bot);
    const WorldPosition targetPosition(target);
    const int8 startDir = urand(0, 1) * 2 - 1;
    const float radiansIncrement = (5.0f / 180.0f) * (M_PI_F);
    const float startAngle = targetPosition.GetAngleTo(botPosition) + urand(0.f,radiansIncrement) * startDir;
    const float distance = frand(minDistance, maxDistance);
    const std::list<ObjectGuid> enemies = AI_VALUE(std::list<ObjectGuid>, "possible targets no los");

    if (ai->HasStrategy("debug move", BotState::BOT_STATE_COMBAT))
    {
        for (uint32 dist = 0; dist < distance; dist++)
        {
            WorldPosition point = targetPosition + WorldPosition(0, dist * cos(startAngle), dist * sin(startAngle), 1.0f);
            Creature* wpCreature = bot->SummonCreature(1, point.getX(), point.getY(), point.getZ(), 0.0f, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(uint32(1000.0f + dist * 100.0f)));
        }
    }

    for (float tryAngle = 0.0f; tryAngle < M_PI_F; tryAngle += radiansIncrement)
    {
        for (int8 tryDir = -1; tryAngle && tryDir < 1; tryDir += 2)
        {
            float pointAngle = startAngle;
            pointAngle += tryAngle * startDir * tryDir;

            WorldPosition point = targetPosition + WorldPosition(0, distance * cos(pointAngle), distance * sin(pointAngle), 0.0f);

            float pointZ = 0.0f;
            if (!point.ResolveFloorHeight(botPosition.getZ(), pointZ))
                continue;
            point.setZ(pointZ);

            if (ai->HasStrategy("debug move", BotState::BOT_STATE_COMBAT))
            {
                Creature* wpCreature = bot->SummonCreature(1, point.getX(), point.getY(), point.getZ(), 0.0f, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(uint32(5000.0f + tryAngle * 1000.0f)));
            }

            // Check if the target is visible from the point
            if (!target->IsWithinLOS(point.getX(), point.getY(), point.getZ() + bot->GetCollisionHeight()))
                continue;

            // Check if the point is not surrounded by other enemies
            if (IsEnemyClose(point, enemies))
                continue;

            // Check if the bot can move to this point.
            if (!botPosition.canPathTo(point,bot))
                continue;

            if (ai->HasStrategy("debug move", BotState::BOT_STATE_COMBAT))
            {
                Creature* wpCreature = bot->SummonCreature(15631, point.getX(), point.getY(), point.getZ(), 0.0f, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(uint32(5000.0f + tryAngle * 1000.0f)));
            }

            return point;
        }
    }



    return botPosition;
}

bool WaitForAttackKeepSafeDistanceAction::IsEnemyClose(const WorldPosition& point, const std::list<ObjectGuid>& enemies) const
{
    for (const ObjectGuid& enemyGUID : enemies)
    {
        Unit* enemy = ai->GetUnit(enemyGUID);
        if (enemy)
        {
            // If the enemy is visible in the same map
            if (enemy->IsWithinLOSInMap(bot))
            {
                // If the enemy is not neutral
                if (enemy->IsHostileTo(bot))
                {
                    const float enemyAttackRange = ((enemy)->GetMeleeRange(bot) + 0.0f) + ATTACK_DISTANCE;
                    const float distanceToPoint = WorldPosition(enemy).sqDistance(point);
                    if (distanceToPoint <= (enemyAttackRange * enemyAttackRange))
                    {
                        return true;
                    }
                }
            }
        }
    }

    return false;
}
