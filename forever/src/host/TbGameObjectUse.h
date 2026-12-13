// Use a game object (a lightwell, a chest, a door, an Alterac Valley banner) through the core's typed handler, once the
// interaction check passed.
#pragma once

#include "GameObject.h"
#include "GameObjectPackets.h"
#include "Player.h"
#include "WorldSession.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
namespace TortoiseBots { namespace run { namespace tasks {
bool SendGameObjectUse(Player* bot, GameObject* go);   // host/run/TbRunTasks.h (kept out of this header: it reached ~556 TUs)
} } }
#endif

namespace tbhost
{

inline bool UseGameObject(Player* bot, GameObject* object)
{
    if (!bot || !object)
        return false;
    if (!bot->GetGameObjectIfCanInteractWith(object->GetGUID()))
        return false;
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    // The engine build sends it through the task ledger, which records the act for a run.
    return TortoiseBots::run::tasks::SendGameObjectUse(bot, object);
#else
    // Without the engine there is no ledger: the same packet into the same core handler.
    WorldSession* session = bot->GetSession();
    if (!session)
        return false;
    WorldPackets::GameObject::GameObjUse packet{ WorldPacket(CMSG_GAME_OBJ_USE) };
    packet.Guid = object->GetGUID();
    session->HandleGameObjectUseOpcode(packet);
    return true;
#endif
}

}
