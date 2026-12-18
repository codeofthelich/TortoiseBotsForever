#include "host/TbHostTransport.h"

#include "DB2Structure.h"
#include "GameObject.h"
#include "GameObjectModel.h"
#include "GameTime.h"
#include "GridDefines.h"
#include "Log.h"
#include "Map.h"
#include "MotionMaster.h"
#include "Player.h"
#include "Timer.h"
#include "Transport.h"
#include "TransportMgr.h"
#include "VMapDefinitions.h"
#include "VehicleDefines.h"
#include "playerbot/policy/travel/TransportWaitPolicy.h"
#include "runtime/policy/movement/TransportFollowPolicy.h"

#include <G3D/Ray.h>
#include <G3D/Vector3.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <vector>

namespace tbhost
{
namespace ride
{
namespace
{

constexpr float kMaxBoardReachYd = 30.0f;   // 2D from the transport's origin: a zeppelin or ship deck reaches ~25 yd from it (#215)
constexpr float kMaxDeckZDiffYd = 2.5f;     // vertical band around the transport's deck surface at (botX, botY)
constexpr float kMaxAttachReseatYd = 10.0f; // a hire ported onto a platform that moved: how far off the deck it is put back
constexpr float kDeckSampleRadiusYd = 26.0f; // #215: the deck is sampled on a grid this far around the origin
constexpr float kDeckSampleStepYd = 2.0f;
constexpr float kDirectStepYd = 10.0f;      // #215: the last metres onto the deck are a straight move (the deck is off the navmesh)
constexpr float kDeckPointRefreshYd = 1.0f; // #215: a boarding point is sampled again when the transport moved this far
constexpr uint32_t kLostTransportGraceMs = 5000; // #215: a cross-map hop removes and re-adds the passenger for a moment
constexpr float kApproachReachYd = 60.0f;
constexpr float kLeaveDockMinDistYd = 100.0f;
constexpr uint32_t kGiveUpMarginMs = 15000;
constexpr uint32_t kMissingTimeoutMs = 30000;
constexpr uint32_t kRescanIntervalMs = 3000;

struct RideState
{
    bool active = false;
    bool boarded = false;
    bool leftStartDock = false;
    bool offDeckRefused = false;
    bool approachPathFailed = false;
    bool arrived = false;
    bool hasBoardingPoint = false;  // #215: the deck point the bot walks to, sampled while the transport stands
    ai::DeckPoint boardingPoint;
    float boardingFromX = 0.0f;     // where the transport stood when the point was sampled
    float boardingFromY = 0.0f;
    uint32_t lostMs = 0;            // #215: how long a boarded bot has not been a passenger
    uint32_t entry = 0;
    uint32_t orderSeq = 0;
    ObjectGuid transportGuid;
    uint32_t startMap = 0;
    float startX = 0.0f;
    float startY = 0.0f;
    float startZ = 0.0f;
    uint32_t waitedMs = 0;
    uint32_t boardedMs = 0;        // time aboard since this ride boarded
    uint32_t expectedArrivalMs = 0; // from boarding to the next dock stop of the route
    uint32_t lastTickMs = 0;       // the ride's own clock, so a throttled or budgeted visit cannot stretch a timeout
    uint32_t nextRescanMs = 0;
    std::string outcome;
};

std::unordered_map<ObjectGuid, RideState>& RideStates()
{
    static std::unordered_map<ObjectGuid, RideState> states;
    return states;
}

float Dist2D(float x1, float y1, float x2, float y2)
{
    float const dx = x1 - x2;
    float const dy = y1 - y2;
    return std::sqrt(dx * dx + dy * dy);
}

struct FoundTransport
{
    TransportBase* base = nullptr;
    WorldObject* obj = nullptr;
    ObjectGuid guid;
    bool stopped = false;
    uint32_t totalPathTimeMs = 0;
};

bool IsMoTransportStopped(Transport const* t)
{
    if (!t)
        return false;
    if (t->IsStopped())
        return true;

    // Regular ships/zeppelins (allowstopping=0) never set GO_DYNFLAG_LO_STOPPED;
    // their dock pauses are reported by TransportTemplate::ComputePosition.
    if (TransportTemplate const* tmpl = sTransportMgr->GetTransportTemplate(t->GetEntry()))
    {
        TransportMovementState moveState = TransportMovementState::Moving;
        if (tmpl->ComputePosition(t->GetTimer(), &moveState, nullptr))
            return moveState != TransportMovementState::Moving;
    }
    return false;
}

bool IsGoTransportStopped(GameObject const* go, uint32_t* outTotalTimeMs = nullptr)
{
    if (!go)
        return false;

    if (TransportAnimation const* anim = sTransportMgr->GetTransportAnimInfo(go->GetEntry()))
    {
        if (outTotalTimeMs)
            *outTotalTimeMs = anim->TotalTime;

        if (go->HasDynamicFlag(GO_DYNFLAG_LO_STOPPED))
            return true;

        if (!go->GetPauseTimes().empty())
            return GameTime::GetGameTimeMS() >= static_cast<uint32_t>(*go->m_gameObjectData->Level);

        if (anim->TotalTime > 0)
        {
            uint32_t progressMs = 0;
            if (Optional<float> pct = go->GetPathProgressForClient())
                progressMs = static_cast<uint32_t>(*pct * static_cast<float>(anim->TotalTime)) % anim->TotalTime;
            else
                progressMs = GameTime::GetGameTimeMS() % anim->TotalTime;

            TransportAnimationEntry const* prev = anim->GetPrevAnimNode(progressMs);
            TransportAnimationEntry const* next = anim->GetNextAnimNode(progressMs);
            if (prev && next)
                return ai::IsTransportAnimPaused(prev->Pos.X, prev->Pos.Y, prev->Pos.Z, next->Pos.X, next->Pos.Y, next->Pos.Z);
        }
    }

    return go->HasDynamicFlag(GO_DYNFLAG_LO_STOPPED);
}

// Finds a transport by GUID on the bot's current map (MO_TRANSPORT or type-11 GAMEOBJECT_TYPE_TRANSPORT).
FoundTransport FindByGuid(Map* map, ObjectGuid const& guid)
{
    FoundTransport out;
    if (!map || guid.IsEmpty())
        return out;

    if (Transport* t = map->GetTransport(guid))
    {
        out.base = t;
        out.obj = t;
        out.guid = t->GetGUID();
        out.stopped = IsMoTransportStopped(t);
        out.totalPathTimeMs = t->GetTransportPeriod();
        return out;
    }

    if (GameObject* go = map->GetGameObject(guid))
    {
        if (TransportBase* tb = go->ToTransportBase())
        {
            out.base = tb;
            out.obj = go;
            out.guid = go->GetGUID();
            out.stopped = IsGoTransportStopped(go, &out.totalPathTimeMs);
            return out;
        }
    }
    return out;
}

// Finds a transport by entry on the bot's current map.
FoundTransport FindByEntry(Player const* bot, Map* map, uint32_t entry)
{
    FoundTransport out;
    if (!bot || !map || !entry)
        return out;

    for (Transport* t : map->GetTransports())
    {
        if (!t || t->GetEntry() != entry)
            continue;
        out.base = t;
        out.obj = t;
        out.guid = t->GetGUID();
        out.stopped = IsMoTransportStopped(t);
        out.totalPathTimeMs = t->GetTransportPeriod();
        return out;
    }

    // Type-11 transports (e.g. Deeprun Tram) are active GameObjects that roam across the whole map,
    // so check the map's spawn store first rather than a 100 yd grid search around the bot.
    GameObject* bestGo = nullptr;
    float bestDist = std::numeric_limits<float>::max();
    for (auto const& pair : map->GetGameObjectBySpawnIdStore())
    {
        GameObject* go = pair.second;
        if (!go || !go->IsInWorld() || go->GetEntry() != entry || !go->ToTransportBase())
            continue;
        float const d = bot->GetDistance(go);
        if (d < bestDist)
        {
            bestDist = d;
            bestGo = go;
        }
    }

    if (!bestGo)
    {
        std::vector<GameObject*> gos;
        bot->GetGameObjectListWithEntryInGrid(gos, entry, 250.0f);
        for (GameObject* go : gos)
        {
            if (!go || go->GetEntry() != entry || !go->ToTransportBase())
                continue;
            float const d = bot->GetDistance(go);
            if (d < bestDist)
            {
                bestDist = d;
                bestGo = go;
            }
        }
    }

    if (bestGo)
    {
        out.base = bestGo->ToTransportBase();
        out.obj = bestGo;
        out.guid = bestGo->GetGUID();
        out.stopped = IsGoTransportStopped(bestGo, &out.totalPathTimeMs);
    }
    return out;
}

bool CheckClassicRoute(uint32_t entry)
{
    if (TransportTemplate const* tmpl = sTransportMgr->GetTransportTemplate(entry))
    {
        std::vector<uint32_t> legMaps;
        legMaps.reserve(tmpl->PathLegs.size());
        for (TransportPathLeg const& leg : tmpl->PathLegs)
            legMaps.push_back(leg.MapId);
        return ai::IsAllowedClassicTransportRoute(entry, legMaps, {}, /*allowTramMap=*/true);
    }

    // Type-11 transports (e.g. Deeprun Tram on map 369) use TransportAnimation rather than TransportTemplate.
    return sTransportMgr->GetTransportAnimInfo(entry) != nullptr;
}

// #215: the deck surface under (x, y), between fromZ and fromZ - 6 yd, on the transport's own model.
// The core never turns collision on for an MO transport's model (Transport::Create sets the go state before CreateModel, and
// GameObject::SetGoState skips transports), and GameObjectModel::IntersectRay answers "no hit" for a model with collision off:
// that is why the old check said has_deck=0 on the Orgrimmar zeppelin every time, also with the bot on the docked deck. The
// model is switched on for this one query and put back as it was (world thread, the maps are not updating here).
bool SampleDeckZAt(WorldObject const* transportObj, PhaseShift const& phaseShift, float x, float y, float fromZ, float& outDeckZ,
                   float searchYd = 6.0f)
{
    if (!transportObj)
        return false;

    if (GameObject const* go = transportObj->ToGameObject())
    {
        if (go->m_model)
        {
            bool const wasEnabled = go->m_model->IsCollisionEnabled();
            go->m_model->EnableCollision(true);
            float maxDist = searchYd;
            G3D::Ray const ray(G3D::Vector3(x, y, fromZ), G3D::Vector3(0.0f, 0.0f, -1.0f));
            bool const hit = go->m_model->IntersectRay(ray, maxDist, /*stopAtFirstHit=*/false, phaseShift, VMAP::ModelIgnoreFlags::Nothing);
            go->m_model->EnableCollision(wasEnabled);
            if (hit)
            {
                outDeckZ = fromZ - maxDist;
                return true;
            }
            return false;
        }
    }

    outDeckZ = transportObj->GetPositionZ();
    return true;
}

bool SampleTransportDeckZ(Player const* bot, WorldObject const* transportObj, float& outDeckZ)
{
    if (!bot)
        return false;
    return SampleDeckZAt(transportObj, bot->GetPhaseShift(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ() + 2.0f, outDeckZ);
}

// #215: the boarding point: the deck is sampled on a grid around the transport's origin at the bot's height band, and the
// sample nearest the bot is the place it walks to (approaching the origin itself ended at the tower edge).
bool SampleBoardingPoint(Player const* bot, WorldObject const* transportObj, ai::DeckPoint& out)
{
    if (!bot || !transportObj || !transportObj->ToGameObject() || !transportObj->ToGameObject()->m_model)
        return false;
    std::vector<ai::DeckPoint> samples;
    float const ox = transportObj->GetPositionX();
    float const oy = transportObj->GetPositionY();
    float const fromZ = bot->GetPositionZ() + kMaxDeckZDiffYd + 0.5f;
    for (float dx = -kDeckSampleRadiusYd; dx <= kDeckSampleRadiusYd; dx += kDeckSampleStepYd)
        for (float dy = -kDeckSampleRadiusYd; dy <= kDeckSampleRadiusYd; dy += kDeckSampleStepYd)
        {
            if (dx * dx + dy * dy > kDeckSampleRadiusYd * kDeckSampleRadiusYd)
                continue;
            float z = 0.0f;
            if (SampleDeckZAt(transportObj, bot->GetPhaseShift(), ox + dx, oy + dy, fromZ, z))
                samples.push_back({ ox + dx, oy + dy, z });
        }
    return ai::PickBoardingPoint(samples, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), kMaxDeckZDiffYd, out);
}

// The last deck sample per bot (#577 review of 87349867f, low): a ride asking for its boarding point every tick would
// cast ~530 rays each; the follow step no longer samples a deck (live rounds 2 and 3). The sample is reused while
// neither the bot nor the platform moved, its stop state is the same, and it is fresh (TransportFollowPolicy
// DeckSampleReusable). Per thread: a map
// updates its bots on one thread, so no lock; a bot read on another thread just samples again.
struct DeckSampleMemo
{
    ObjectGuid platform;
    float bx = 0.0f, by = 0.0f, bz = 0.0f;
    float px = 0.0f, py = 0.0f, pz = 0.0f;
    uint32_t atMs = 0;
    bool stopped = false;
    bool found = false;
    ai::DeckPoint point;
};

bool FindBoardingPoint(Player const* bot, WorldObject const* transportObj, ai::DeckPoint& out)
{
    if (!bot || !transportObj)
        return false;
    static thread_local std::unordered_map<uint64_t, DeckSampleMemo> memos;
    uint32_t const now = GameTime::GetGameTimeMS();
    DeckSampleMemo& memo = memos[bot->GetGUID().GetCounter()];
    float const botMoved = std::sqrt((bot->GetPositionX() - memo.bx) * (bot->GetPositionX() - memo.bx) +
        (bot->GetPositionY() - memo.by) * (bot->GetPositionY() - memo.by) + (bot->GetPositionZ() - memo.bz) * (bot->GetPositionZ() - memo.bz));
    float const platformMoved = std::sqrt((transportObj->GetPositionX() - memo.px) * (transportObj->GetPositionX() - memo.px) +
        (transportObj->GetPositionY() - memo.py) * (transportObj->GetPositionY() - memo.py) +
        (transportObj->GetPositionZ() - memo.pz) * (transportObj->GetPositionZ() - memo.pz));
    // A type-11 lift or the tram keeps its object position while its animation runs: the stop state is part of the key.
    bool const stopped = FindByGuid(bot->GetMap(), transportObj->GetGUID()).stopped;
    if (memo.atMs != 0 && ai::TransportFollowPolicy::DeckSampleReusable(
            memo.platform == transportObj->GetGUID() && memo.stopped == stopped, now - memo.atMs, botMoved, platformMoved))
    {
        out = memo.point;
        return memo.found;
    }
    memo.platform = transportObj->GetGUID();
    memo.bx = bot->GetPositionX(); memo.by = bot->GetPositionY(); memo.bz = bot->GetPositionZ();
    memo.px = transportObj->GetPositionX(); memo.py = transportObj->GetPositionY(); memo.pz = transportObj->GetPositionZ();
    memo.atMs = now ? now : 1;
    memo.stopped = stopped;
    memo.found = SampleBoardingPoint(bot, transportObj, memo.point);
    out = memo.point;
    return memo.found;
}

// #577: the deck point is off the navmesh, and a path to it can end on the polygon BELOW a deck that
// stands at station-floor height over its trench, the sea or a shaft (the tram car, the lift, a ship): the bot then
// walks off the floor and under it. The last navmesh point is the first ground point at the deck's level on the line
// from the deck point toward the bot (the station floor or pier next to the deck); the deck is one straight step from
// there. Static ground only: the platform's own model is dynamic and, with its collision on, answers its roof above the
// deck. No such ground (a deck over open water with no pier in line) refuses the approach.
bool FindDeckEdge(Player const* bot, ai::DeckPoint const& deckPoint, ai::DeckPoint& out)
{
    Map* const map = bot ? bot->GetMap() : nullptr;
    if (!map)
        return false;
    float const searchTop = deckPoint.z + kMaxDeckZDiffYd + 0.5f;
    auto const floorAt = [map, bot, searchTop](float x, float y, float& floorZ)
    {
        float const z = map->GetStaticHeight(bot->GetPhaseShift(), x, y, searchTop);
        if (z <= INVALID_HEIGHT)
            return false;
        floorZ = z;
        return true;
    };
    return ai::FindDeckEdgePoint(deckPoint.x, deckPoint.y, deckPoint.z, bot->GetPositionX(), bot->GetPositionY(),
        kMaxDeckZDiffYd, floorAt, out);
}

// The docks the route stands at, on the route's own clock: the segment delays of the transport template.
std::vector<ai::TransportStop> RouteStops(TransportTemplate const* tmpl)
{
    std::vector<ai::TransportStop> stops;
    if (!tmpl)
        return stops;
    for (TransportPathLeg const& leg : tmpl->PathLegs)
        for (TransportPathSegment const& seg : leg.Segments)
            if (seg.Delay > 0)
                stops.push_back({ seg.SegmentEndArrivalTimestamp, seg.Delay });
    return stops;
}

} // namespace

WorldObject* PlatformObjectOf(Unit const* unit)
{
    if (!unit || !unit->GetTransport() || !unit->IsInWorld())
        return nullptr;
    FoundTransport const found = FindByGuid(unit->GetMap(), unit->GetTransGUID());
    return found.base ? found.obj : nullptr;
}

bool PlatformStopped(WorldObject const* platform)
{
    if (!platform || !platform->IsInWorld())
        return false;
    FoundTransport const found = FindByGuid(platform->GetMap(), platform->GetGUID());
    return found.base && found.stopped;
}

bool AttachPassengerOnLift(Player* bot, WorldObject const* platform, bool clampToCabin)
{
    if (!bot || !platform)
        return false;
    FoundTransport const found = FindByGuid(bot->GetMap(), platform->GetGUID());
    if (!found.base || !found.obj)
        return false;
    if (bot->GetTransport() == found.base)
        return true;
    // A passenger of another transport (a vehicle, a ship, another lift) is never stolen onto this one.
    if (bot->GetTransport())
        return false;

    // A lift's deck is client-side collision: a bot walked onto it drops through, so it boards from the landing and the
    // attach puts it at the deck's edge. The rider then walks the rest of the way inside the cabin (a spline launched on
    // a passenger is a transport-frame spline, Unit::UpdateSplinePosition keeps the local offset in step), which looks
    // like stepping on and does not fight the core's own passenger update.
    Position const world(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetOrientation());
    Position local = found.base->GetPositionOffsetTo(world);
    // Inside a circle well clear of the rim (a lift deck is only a few yards wide and some are narrower than others),
    // and at the platform's own height, never below it: the landing floor can sit a little under the deck and a
    // passenger attached at its own z had its feet in the boards.
    constexpr float kEdgeYd = 1.2f;
    float const reach = std::hypot(local.GetPositionX(), local.GetPositionY());
    float const x = clampToCabin && reach > kEdgeYd ? local.GetPositionX() * kEdgeYd / reach : local.GetPositionX();
    float const y = clampToCabin && reach > kEdgeYd ? local.GetPositionY() * kEdgeYd / reach : local.GetPositionY();
    float const z = std::clamp(local.GetPositionZ(), 0.0f, 0.3f);
    local.Relocate(x, y, z, local.GetOrientation());
    found.base->AddPassenger(bot, local);
    TC_LOG_INFO("tortoisebots", "[W5] lift-attach bot={} platform={} local={:.2f} {:.2f} {:.2f}", bot->GetName(),
        found.guid.ToString(), local.GetPositionX(), local.GetPositionY(), local.GetPositionZ());
    return bot->GetTransport() == found.base;
}

// #577: the deck surface under the (x, y) of `bot`, searched from above both the bot and the platform's origin, so a
// passenger that a moving-platform teleport left yards above or below the deck still finds the surface it belongs on.
static bool SampleDeckZUnderBot(Player const* bot, WorldObject const* platform, float fromZPad, float& outDeckZ)
{
    GameObject const* go = platform->ToGameObject();
    if (!go || !go->m_model)
        return false;
    float const botZ = bot->GetPositionZ();
    float const platformZ = platform->GetPositionZ();
    float const top = std::max(botZ, platformZ) + kMaxDeckZDiffYd + fromZPad;
    float const bottom = std::min(botZ, platformZ) - kMaxDeckZDiffYd - fromZPad;
    float const searchYd = std::max(6.0f, top - bottom);
    return SampleDeckZAt(platform, bot->GetPhaseShift(), bot->GetPositionX(), bot->GetPositionY(), top, outDeckZ, searchYd);
}

bool ResetPassengerOnDeck(Player* bot, WorldObject const* platform)
{
    if (!bot || !platform)
        return false;
    TransportBase* const base = bot->GetTransport();
    if (!base || bot->GetTransGUID() != platform->GetGUID())
        return false;

    // A vehicle seat is not a deck: the ride samplers never answer for one, and Vehicle::AddPassenger aborts.
    GameObject const* go = platform->ToGameObject();
    if (!go || !go->m_model)
        return false;

    // The ride's own sample first: a passenger standing on the surface under its feet is on the deck, whatever else the
    // hull has further up (a lower deck is not moved onto an upper one).
    float nearZ = 0.0f;
    if (SampleTransportDeckZ(bot, platform, nearZ) &&
        !ai::TransportFollowPolicy::PassengerOffDeck(bot->GetTransOffsetZ(), nearZ - platform->GetPositionZ(), kMaxDeckZDiffYd))
        return false;

    float deckZ = 0.0f;
    if (!SampleDeckZUnderBot(bot, platform, 0.5f, deckZ))
    {
        // No deck surface under it: it must not stay cargo on a hull it can never walk on. Detach and let the follow
        // (or the host catch-up) recover it; keeping it attached would hold it at the offset forever.
        base->RemovePassenger(bot);
        TC_LOG_INFO("tortoisebots", "[W5] ride-reseat-detached bot={} platform={} local-z={}",
            bot->GetName(), platform->GetGUID().ToString(), bot->GetTransOffsetZ());
        return true;
    }

    float const deckLocalZ = deckZ - platform->GetPositionZ();
    if (!ai::TransportFollowPolicy::PassengerOffDeck(bot->GetTransOffsetZ(), deckLocalZ, kMaxDeckZDiffYd))
        return false;

    Position offset = base->GetPositionOffsetTo(bot->GetPosition());
    offset.Relocate(offset.GetPositionX(), offset.GetPositionY(), deckLocalZ, offset.GetOrientation());
    base->RemovePassenger(bot);
    base->AddPassenger(bot, offset);
    if (Map* const map = bot->GetMap())
        map->PlayerRelocation(bot, bot->GetPositionX(), bot->GetPositionY(), deckZ, bot->GetOrientation());
    TC_LOG_INFO("tortoisebots", "[W5] ride-reseat bot={} platform={} local-z={} deck-local-z={}",
        bot->GetName(), platform->GetGUID().ToString(), bot->GetTransOffsetZ(), deckLocalZ);
    return true;
}

bool AttachPassengerOnDeck(Player* bot, WorldObject const* platform)
{
    if (!bot || !platform)
        return false;
    FoundTransport const found = FindByGuid(bot->GetMap(), platform->GetGUID());
    if (!found.base || !found.obj)
        return false;
    if (bot->GetTransport() == found.base)
        return true;
    GameObject const* go = found.obj->ToGameObject();
    if (!go || !go->m_model)
        return false;
    float deckZ = 0.0f;
    if (!SampleDeckZUnderBot(bot, found.obj, 0.5f, deckZ))
        return false;
    bool const onDeck = ai::IsOnTransportDeck(true, bot->GetPositionZ(), deckZ, kMaxDeckZDiffYd);
    if (!onDeck && std::fabs(bot->GetPositionZ() - deckZ) > kMaxAttachReseatYd)
        return false;
    Position const onDeckPoint(bot->GetPositionX(), bot->GetPositionY(), deckZ, bot->GetOrientation());
    found.base->AddPassenger(bot, found.base->GetPositionOffsetTo(onDeckPoint));
    // A teleport onto a platform that moved during the port lands yards off the deck: put the hire on the surface it is
    // being boarded on, explicitly, rather than let it stand in the air (the deck moves, a non-passenger does not).
    Map* const map = bot->GetMap();
    if (!onDeck && map)
        map->PlayerRelocation(bot, onDeckPoint.GetPositionX(), onDeckPoint.GetPositionY(), deckZ, bot->GetOrientation());
    TC_LOG_INFO("tortoisebots", "[W5] ride-attach bot={} platform={} local-z={} reseat={}",
        bot->GetName(), found.guid.ToString(), bot->GetTransOffsetZ(), onDeck ? 0 : 1);
    return true;
}

bool StartRide(Player* bot, uint32_t transportEntry, std::string* stateOut, uint32_t orderSeq)
{
    if (stateOut)
        stateOut->clear();
    if (!bot || !transportEntry)
    {
        if (stateOut)
            *stateOut = "bad-args";
        return false;
    }

    Map* map = bot->FindMap();
    if (!map)
    {
        if (stateOut)
            *stateOut = "no-map";
        return false;
    }

    if (!CheckClassicRoute(transportEntry))
    {
        if (stateOut)
            *stateOut = "non-classic-route";
        TC_LOG_INFO("tortoisebots", "[W5] ride-refused bot={} entry={} code=non-classic-route map={}",
            bot->GetName(), transportEntry, map->GetId());
        return false;
    }

    RideState& rs = RideStates()[bot->GetGUID()];
    rs = RideState{};
    rs.active = true;
    rs.entry = transportEntry;
    rs.orderSeq = orderSeq;
    rs.startMap = map->GetId();
    rs.startX = bot->GetPositionX();
    rs.startY = bot->GetPositionY();
    rs.startZ = bot->GetPositionZ();
    rs.nextRescanMs = kRescanIntervalMs;
    uint32_t const startMs = getMSTime();
    rs.lastTickMs = startMs ? startMs : 1;

    FoundTransport const found = FindByEntry(bot, map, transportEntry);
    if (found.obj)
        rs.transportGuid = found.guid;

    rs.outcome = ai::RideOrderResult(true, false, false, false, "");
    if (stateOut)
        *stateOut = rs.outcome;

    TC_LOG_INFO("tortoisebots", "[W5] ride-wait bot={} entry={} guid={} map={}",
        bot->GetName(), transportEntry, rs.transportGuid.ToString(), map->GetId());
    return true;
}

void TickRide(Player* bot, uint32_t diffMs)
{
    if (!bot)
        return;

    auto it = RideStates().find(bot->GetGUID());
    if (it == RideStates().end() || !it->second.active)
        return;

    // Mid-teleport (e.g. far-teleport across continents): FindMap() is null, do nothing this tick.
    Map* map = bot->FindMap();
    if (!map)
        return;

    RideState& rs = it->second;

    // The ride runs from BotMgr's visit, which a budgeted bot may skip for whole seconds: the elapsed time is
    // read here, not taken from the caller's step, so waited/boarded timeouts cannot stretch with the cadence.
    uint32_t const nowMs = getMSTime();
    uint32_t const elapsedMs = rs.lastTickMs ? getMSTimeDiff(rs.lastTickMs, nowMs) : diffMs;
    rs.lastTickMs = nowMs ? nowMs : 1;
    rs.waitedMs += elapsedMs;
    if (rs.boarded)
        rs.boardedMs += elapsedMs;

    FoundTransport found = FindByGuid(map, rs.transportGuid);
    if (ai::ShouldRescanTransport(found.obj != nullptr, rs.waitedMs, rs.nextRescanMs))
    {
        rs.nextRescanMs = rs.waitedMs + kRescanIntervalMs;
        found = FindByEntry(bot, map, rs.entry);
        if (found.obj)
            rs.transportGuid = found.guid;
    }

    // A map flip can run the worldport ack before the new map's object store holds the ship's instance, and the
    // lookup then finds nothing while the bot is still a passenger. The passenger pointer names the transport
    // itself and an MO transport's clock runs for every map instance, so the dock pause is read from it until
    // the lookup lands; without this the ride on the destination map was blind to its own dock.
    if (!found.obj && rs.boarded)
    {
        if (Transport* passengerTransport = dynamic_cast<Transport*>(bot->GetTransport()))
        {
            if (passengerTransport->GetEntry() == rs.entry &&
                (rs.transportGuid.IsEmpty() || passengerTransport->GetGUID() == rs.transportGuid))
            {
                found.base = passengerTransport;
                found.obj = passengerTransport;
                found.guid = passengerTransport->GetGUID();
                found.stopped = IsMoTransportStopped(passengerTransport);
                found.totalPathTimeMs = passengerTransport->GetTransportPeriod();
                if (rs.transportGuid.IsEmpty())
                    rs.transportGuid = found.guid;
            }
        }
    }

    uint32_t totalPathTimeMs = found.totalPathTimeMs;
    if (!totalPathTimeMs)
    {
        if (TransportTemplate const* tmpl = sTransportMgr->GetTransportTemplate(rs.entry))
            totalPathTimeMs = tmpl->TotalPathTime;
        else if (TransportAnimation const* anim = sTransportMgr->GetTransportAnimInfo(rs.entry))
            totalPathTimeMs = anim->TotalTime;
    }

    bool const currentlyOnBoard = bot->GetTransport() != nullptr &&
        (!rs.transportGuid.IsEmpty() ? bot->GetTransport()->GetTransportGUID() == rs.transportGuid : true);

    // #215 stale state: boarded, and no longer a passenger. After the grace the order fails instead of answering
    // pending:aboard for ever (live 2026-11-22: he fell off the Orgrimmar tower and stayed "aboard" with transport=none).
    if (rs.boarded && !rs.arrived)
    {
        rs.lostMs = currentlyOnBoard ? 0 : rs.lostMs + elapsedMs;
        if (ai::HasLostTransport(rs.boarded, rs.arrived, currentlyOnBoard, rs.lostMs, kLostTransportGraceMs))
        {
            rs.active = false;
            rs.boarded = false;
            rs.outcome = ai::RideOrderResult(false, false, false, false, "lost-transport");
            TC_LOG_INFO("tortoisebots", "[W5] ride-giveup bot={} entry={} code=lost-transport lost_ms={} map={}",
                bot->GetName(), rs.entry, rs.lostMs, map->GetId());
            return;
        }
        if (!currentlyOnBoard)
            return;   // inside the grace: no new boarding somewhere else
    }

    if (rs.boarded && found.obj)
    {
        float const distFromStart = Dist2D(found.obj->GetPositionX(), found.obj->GetPositionY(), rs.startX, rs.startY);
        if (ai::HasLeftStartDock(map->GetId() == rs.startMap, found.stopped, distFromStart, kLeaveDockMinDistYd))
            rs.leftStartDock = true;
    }

    bool const atDestinationDock = rs.boarded && rs.leftStartDock && found.obj && found.stopped &&
        (map->GetId() != rs.startMap || Dist2D(found.obj->GetPositionX(), found.obj->GetPositionY(), rs.startX, rs.startY) > kLeaveDockMinDistYd);

    float const distToDeck = found.obj ? Dist2D(bot->GetPositionX(), bot->GetPositionY(), found.obj->GetPositionX(), found.obj->GetPositionY()) : 9999.0f;

    bool hasDeckZ = false;
    float deckZ = 0.0f;
    if (!rs.boarded && found.obj && found.stopped && !atDestinationDock && distToDeck <= kMaxBoardReachYd)
    {
        hasDeckZ = SampleTransportDeckZ(bot, found.obj, deckZ);
        if (!ai::IsOnTransportDeck(hasDeckZ, bot->GetPositionZ(), deckZ, kMaxDeckZDiffYd))
        {
            if (!rs.offDeckRefused)
            {
                rs.offDeckRefused = true;
                TC_LOG_INFO("tortoisebots", "[W5] ride-board-refused bot={} entry={} code=off-deck bot_z={:.2f} deck_z={:.2f} has_deck={}",
                    bot->GetName(), rs.entry, bot->GetPositionZ(), deckZ, hasDeckZ ? 1 : 0);
            }
        }
        else
        {
            rs.offDeckRefused = false;
        }
    }
    else
    {
        rs.offDeckRefused = false;
    }

    ai::TransportWaitInput in;
    in.mapReady = true;
    in.onBoard = rs.boarded && currentlyOnBoard;
    in.transportFound = found.obj != nullptr;
    in.transportStopped = found.stopped;
    in.atDestinationDock = atDestinationDock;
    in.distanceToDeck = distToDeck;
    in.maxBoardRange = kMaxBoardReachYd;
    in.approachRange = kApproachReachYd;
    in.hasDeckZ = hasDeckZ;
    in.botZ = bot->GetPositionZ();
    in.deckZ = deckZ;
    in.maxDeckZDiff = kMaxDeckZDiffYd;
    in.approachPathFailed = rs.approachPathFailed;
    in.waitedMs = rs.waitedMs;
    in.totalPathTimeMs = totalPathTimeMs;
    in.marginMs = kGiveUpMarginMs;
    in.missingTimeoutMs = kMissingTimeoutMs;
    in.boardedMs = rs.boardedMs;
    in.expectedArrivalMs = rs.expectedArrivalMs;

    switch (ai::DecideTransportWait(in))
    {
        case ai::TransportWaitStep::Board:
        {
            if (found.base && found.obj)
            {
                bot->GetMotionMaster()->Clear();
                bot->StopMoving();
                // Where the bot stands, in the transport's own frame: boarding never moves it.
                found.base->AddPassenger(bot, found.base->GetPositionOffsetTo(bot->GetPosition()));
                rs.boarded = true;
                rs.offDeckRefused = false;
                rs.boardedMs = 0;
                if (Transport* boardedTransport = dynamic_cast<Transport*>(found.base))
                    rs.expectedArrivalMs = ai::ExpectedArrivalMs(RouteStops(sTransportMgr->GetTransportTemplate(rs.entry)),
                        boardedTransport->GetTimer(), totalPathTimeMs);
                else
                    rs.expectedArrivalMs = totalPathTimeMs;  // no template clock: one whole animation cycle
                rs.outcome = ai::RideOrderResult(true, true, false, false, "");
                TC_LOG_INFO("tortoisebots", "[W5] ride-board bot={} entry={} guid={} map={} expected_ms={}",
                    bot->GetName(), rs.entry, rs.transportGuid.ToString(), map->GetId(), rs.expectedArrivalMs);
            }
            break;
        }
        case ai::TransportWaitStep::Approach:
        {
            // #215: walk to a point on the deck, not to the transport's origin (that ended at the tower edge). Far: the navmesh
            // path toward it (it ends at the dock edge, the deck is off the navmesh); near: one straight step onto the deck.
            if (found.obj && (!rs.hasBoardingPoint ||
                Dist2D(found.obj->GetPositionX(), found.obj->GetPositionY(), rs.boardingFromX, rs.boardingFromY) > kDeckPointRefreshYd))
            {
                rs.hasBoardingPoint = FindBoardingPoint(bot, found.obj, rs.boardingPoint);
                rs.boardingFromX = found.obj->GetPositionX();
                rs.boardingFromY = found.obj->GetPositionY();
                if (rs.hasBoardingPoint)
                    TC_LOG_INFO("tortoisebots", "[W5] ride-deck-point bot={} entry={} x={:.2f} y={:.2f} z={:.2f} map={}",
                        bot->GetName(), rs.entry, rs.boardingPoint.x, rs.boardingPoint.y, rs.boardingPoint.z, map->GetId());
            }
            if (found.obj && !rs.hasBoardingPoint)
            {
                // No deck surface at the bot's height near the transport: wait (it may still be docking) until the give-up.
                rs.outcome = ai::RideOrderResult(rs.active, rs.boarded, rs.arrived, rs.offDeckRefused, "");
                break;
            }
            if (found.obj && !bot->isMoving())
            {
                ai::DeckPoint const& p = rs.boardingPoint;
                float const d = Dist2D(bot->GetPositionX(), bot->GetPositionY(), p.x, p.y);
                if (ai::ChooseDeckApproach(d, kDirectStepYd) == ai::DeckApproachMode::Direct)
                    bot->GetMotionMaster()->MovePoint(0, p.x, p.y, p.z, /*generatePath=*/false);
                else
                {
                    // #577: the walk ends on the floor edge next to the deck, never on the navmesh
                    // answer for the deck point itself, which can be the polygon under the deck. From the edge, the
                    // deck is the same straight step at its own z.
                    ai::DeckPoint edge;
                    if (!FindDeckEdge(bot, p, edge))
                    {
                        rs.approachPathFailed = true;
                        rs.active = false;
                        rs.outcome = ai::RideOrderResult(false, false, false, false, "no-path");
                        TC_LOG_INFO("tortoisebots", "[W5] ride-giveup bot={} entry={} code=no-path map={}",
                            bot->GetName(), rs.entry, map->GetId());
                        break;
                    }
                    if (Dist2D(bot->GetPositionX(), bot->GetPositionY(), edge.x, edge.y) < 2.0f)
                        bot->GetMotionMaster()->MovePoint(0, p.x, p.y, p.z, /*generatePath=*/false);
                    else
                        bot->GetMotionMaster()->MovePoint(0, edge.x, edge.y, edge.z, /*generatePath=*/true);
                }
            }
            rs.outcome = ai::RideOrderResult(rs.active, rs.boarded, rs.arrived, rs.offDeckRefused, "");
            break;
        }
        case ai::TransportWaitStep::Leave:
        {
            if (TransportBase* tb = bot->GetTransport())
                tb->RemovePassenger(bot);
            rs.active = false;
            rs.arrived = true;
            rs.outcome = ai::RideOrderResult(false, true, true, false, "");
            TC_LOG_INFO("tortoisebots", "[W5] ride-leave bot={} entry={} guid={} map={}",
                bot->GetName(), rs.entry, rs.transportGuid.ToString(), map->GetId());
            break;
        }
        case ai::TransportWaitStep::StepOff:
        {
            // The ride passed its expected dock by a whole cycle: get off at this stop rather than stay aboard
            // for ever. The order fails with a reason instead of pretending it arrived.
            if (TransportBase* tb = bot->GetTransport())
                tb->RemovePassenger(bot);
            rs.active = false;
            rs.outcome = ai::RideOrderResult(false, true, false, false, "ride-timeout");
            TC_LOG_INFO("tortoisebots", "[W5] ride-leave bot={} entry={} guid={} map={} reason=ride-timeout boarded_ms={} expected_ms={}",
                bot->GetName(), rs.entry, rs.transportGuid.ToString(), map->GetId(), rs.boardedMs, rs.expectedArrivalMs);
            break;
        }
        case ai::TransportWaitStep::GiveUp:
        {
            std::string const failCode = rs.approachPathFailed ? "no-path"
                : (rs.boarded ? "ride-timeout"
                    : (!found.obj ? "not-found" : (rs.offDeckRefused ? "off-deck" : "timeout")));
            rs.active = false;
            rs.outcome = ai::RideOrderResult(false, rs.boarded, false, rs.offDeckRefused, failCode);
            TC_LOG_INFO("tortoisebots", "[W5] ride-giveup bot={} entry={} code={} waited_ms={} total_ms={} map={}",
                bot->GetName(), rs.entry, failCode, rs.waitedMs, totalPathTimeMs, map->GetId());
            break;
        }
        case ai::TransportWaitStep::Wait:
        default:
            rs.outcome = ai::RideOrderResult(rs.active, rs.boarded, rs.arrived, rs.offDeckRefused, "");
            break;
    }
}

bool PollOrderErrand(Player const* bot, uint32_t orderSeq, std::string& outResult)
{
    if (!bot || orderSeq == 0)
        return false;
    auto it = RideStates().find(bot->GetGUID());
    if (it == RideStates().end())
        return false;
    RideState const& rs = it->second;
    if (rs.orderSeq != orderSeq || rs.outcome.empty())
        return false;
    outResult = rs.outcome;
    return true;
}

void CancelOrderErrand(Player const* bot)
{
    if (!bot)
        return;
    auto it = RideStates().find(bot->GetGUID());
    if (it == RideStates().end())
        return;
    it->second.active = false;
    it->second.orderSeq = 0;
    it->second.outcome.clear();
}

bool HoldsMovement(Player const* bot)
{
    if (!bot)
        return false;
    auto it = RideStates().find(bot->GetGUID());
    return it != RideStates().end() && ai::RideHoldsMovement(it->second.active, it->second.arrived);
}

bool OrderErrandAtLogout(ObjectGuid const& botGuid, uint32_t& orderSeq, std::string& result)
{
    orderSeq = 0;
    result.clear();
    auto const it = RideStates().find(botGuid);
    if (it == RideStates().end() || it->second.orderSeq == 0)
        return false;
    orderSeq = it->second.orderSeq;
    if (!it->second.active)
        result = it->second.outcome;
    return true;
}

bool IsOnBoard(Player const* bot)
{
    return bot && bot->GetTransport() != nullptr;
}

ObjectGuid CurrentTransportGuid(Player const* bot)
{
    if (!bot || !bot->GetTransport())
        return ObjectGuid::Empty;
    return bot->GetTransport()->GetTransportGUID();
}

} // namespace ride
} // namespace tbhost
