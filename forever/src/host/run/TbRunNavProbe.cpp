// #1248: see TbRunNavProbe.h. Built with TORTOISEBOTS_SLICE1 only.
#include "host/run/TbRunNavProbe.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "host/TbCoreGlue.h"

#include "MMapManager.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace TortoiseBots
{
namespace run
{
namespace navprobe
{
namespace
{
// The node pool of the probe's own query (the candidate polygons are read through it).
constexpr int kProbeMaxNodes = 2048;
// The polygons kept under each end (stacked floors, a ledge over a lava floor); more than this makes the set incomplete.
constexpr int kProbeCandidates = 8;
constexpr int kProbeQueryPolys = 128;
constexpr unsigned short kAllFlags = 0xffff;

struct Candidates
{
    dtPolyRef refs[kProbeCandidates];
    float points[kProbeCandidates][3];
    int count = 0;
    // Every polygon the box holds is among the candidates: no overflow of the query's buffer, none past the candidate cap
    // and none lost to a failed closest-point read. An incomplete set proves nothing.
    bool complete = true;
};

// The world position to Detour's (y, z, x) layout, the one the core and the travel generator use.
void ToDetour(float x, float y, float z, float* out)
{
    out[0] = y;
    out[1] = z;
    out[2] = x;
}

bool TileLoaded(dtNavMesh const* mesh, float const* point)
{
    int tx = 0;
    int ty = 0;
    mesh->calcTileLoc(point, &tx, &ty);
    return mesh->getTileAt(tx, ty, 0) != nullptr;
}

// The polygons the point stands over or near inside the box, nearest first, at most kProbeCandidates; `complete` says whether
// that is every polygon in the box. False: the query itself failed (the caller reports Failed); an empty list with true is
// "no polygon in the box".
bool Collect(dtNavMeshQuery const& query, dtQueryFilter const& filter, float const* point, float const* extents, Candidates& out)
{
    out.count = 0;
    out.complete = true;
    dtPolyRef polys[kProbeQueryPolys];
    int polyCount = 0;
    dtStatus const found = query.queryPolygons(point, extents, &filter, polys, &polyCount, kProbeQueryPolys);
    if (dtStatusFailed(found))
        return false;
    // Detour's overflow is a success that returns an unspecified subset of the polygons.
    if (dtStatusDetail(found, DT_BUFFER_TOO_SMALL) || polyCount >= kProbeQueryPolys)
        out.complete = false;
    struct Hit
    {
        float dist;
        dtPolyRef ref;
        float point[3];
    };
    std::vector<Hit> hits;
    for (int i = 0; i < polyCount; ++i)
    {
        Hit hit;
        hit.ref = polys[i];
        bool over = false;
        if (dtStatusFailed(query.closestPointOnPoly(polys[i], point, hit.point, &over)))
        {
            out.complete = false; // a polygon of the box that could not be read is a dropped polygon
            continue;
        }
        float const dx = hit.point[0] - point[0];
        float const dy = hit.point[1] - point[1];
        float const dz = hit.point[2] - point[2];
        hit.dist = dx * dx + dy * dy + dz * dz;
        hits.push_back(hit);
    }
    std::sort(hits.begin(), hits.end(), [](Hit const& a, Hit const& b) { return a.dist < b.dist; });
    for (Hit const& hit : hits)
    {
        if (out.count >= kProbeCandidates)
        {
            out.complete = false; // polygons past the cap are never searched from
            break;
        }
        out.refs[out.count] = hit.ref;
        out.points[out.count][0] = hit.point[0];
        out.points[out.count][1] = hit.point[1];
        out.points[out.count][2] = hit.point[2];
        ++out.count;
    }
    return true;
}
} // namespace

facts::NavProbe ProbeRoute(std::uint32_t mapId, std::uint32_t instanceId, float ax, float ay, float az, float bx, float by,
    float bz)
{
    // The documented pattern for a search off a map-update thread: the thread flag, then the shared tile lock for the whole
    // search; the query is this call's own (the instance's shared query is not thread-safe).
    MMAP::ScopedThreadNavMeshQuery threadQuery;
    MMAP::NavMeshReadLock lock;
    MMAP::MMapManager* mmap = MMAP::MMapManager::instance();
    dtNavMesh* mesh = mmap ? mmap->GetNavMesh(mapId, instanceId) : nullptr;
    if (!mesh)
        return facts::NavProbe::NotRun;
    dtNavMeshQuery query;
    if (dtStatusFailed(query.init(mesh, kProbeMaxNodes)))
        return facts::NavProbe::NotRun;

    float member[3];
    float lead[3];
    ToDetour(ax, ay, az, member);
    ToDetour(bx, by, bz, lead);
    // The member's whole picking box must lie on loaded tiles: a polygon of an unloaded neighbouring tile within the box would
    // be missed, and "no polygon here" would then be a lie. The lead bot's own tile too.
    float const memberBoxHalf = 3.0f;
    for (int cx = -1; cx <= 1; cx += 2)
    {
        for (int cz = -1; cz <= 1; cz += 2)
        {
            float const corner[3] = { member[0] + cx * memberBoxHalf, member[1], member[2] + cz * memberBoxHalf };
            if (!TileLoaded(mesh, corner))
                return facts::NavProbe::TileMissing;
        }
    }
    if (!TileLoaded(mesh, member) || !TileLoaded(mesh, lead))
        return facts::NavProbe::TileMissing;

    dtQueryFilter filter;
    filter.setIncludeFlags(kAllFlags);
    filter.setExcludeFlags(0);

    // The lead bot's polygons: the core's own first box, then its tall box (a lead bot a little off the floor).
    Candidates leadPolys;
    float leadBox[3] = { 3.0f, 5.0f, 3.0f };
    if (!Collect(query, filter, lead, leadBox, leadPolys))
        return facts::NavProbe::Failed;
    if (!leadPolys.count && !leadPolys.complete)
        return facts::NavProbe::Failed; // polygons were there but could not be read: neither on nor off the mesh
    if (!leadPolys.count)
    {
        leadBox[1] = 50.0f;
        if (!Collect(query, filter, lead, leadBox, leadPolys))
            return facts::NavProbe::Failed;
    }
    if (!leadPolys.count)
        return leadPolys.complete ? facts::NavProbe::LeadOffMesh : facts::NavProbe::Failed;
    if (!leadPolys.complete)
        return facts::NavProbe::Failed; // a polygon set of either end that is not complete proves nothing

    Candidates memberPolys;
    float const memberBox[3] = { memberBoxHalf, 5.0f, memberBoxHalf };
    if (!Collect(query, filter, member, memberBox, memberPolys))
        return facts::NavProbe::Failed;
    if (!memberPolys.count)
        return memberPolys.complete ? facts::NavProbe::MemberOffMesh : facts::NavProbe::Failed;

    // The member stands on at least one polygon: it is on the mesh, and nothing is proven either way. No route is searched
    // for and no flood is made (a no-route answer over a mesh with unloaded tiles proved nothing, #1248).
    return facts::NavProbe::MemberOnMesh;
}
} // namespace navprobe
} // namespace run
} // namespace TortoiseBots

#endif // TORTOISEBOTS_SLICE1
