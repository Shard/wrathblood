// The few C entry points nav needs over the vendored Detour. Ported from WrathPlus's
// crates/wrathplus-nav/csrc/nav_shim.cpp. New here: every tile is checked before Detour, which
// trusts its data, may see it; a search stays inside the cells it was asked for; one finder serves
// all maps; and a route also gets the ground's height between its corners.
//
// Positions cross this file's edge as WoW x, y, z. Detour's own order is y, z, x.
// Nothing here is locked: one thread owns a finder and the meshes it searches.
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <sys/mman.h>
#include "DetourAlloc.h"
#include "DetourCommon.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshQuery.h"

static_assert(sizeof(dtPolyRef) == 8, "the server's mmaps need 64-bit polygon references");
static_assert(sizeof(dtNavMeshParams) == 28, "dtNavMeshParams is read from a file");
static_assert(sizeof(dtMeshHeader) == 100 && sizeof(dtPoly) == 32 && sizeof(dtLink) == 16 &&
              sizeof(dtPolyDetail) == 12 && sizeof(dtBVNode) == 16 && sizeof(dtOffMeshConnection) == 36,
              "a tile's parts are read from a file");

namespace {

const float GRID = 533.33333f;
const float WORLD = 17066.666f;      // half the width of a map, in yards
const float DEEP = 20000.0f;         // no ground is higher or lower than this
const int MAX_POLYS = 1024;          // as WrathPlus: polygons in one route
const int MAX_CORNERS = 512;         // as WrathPlus: corners in one route
const int MAX_CROSSINGS = MAX_POLYS + MAX_CORNERS + 2;
const int MAX_ZONES = 64;            // as WrathPlus: circles to avoid in one search
const float SAMPLE = 1.0f;           // how often the ground is looked at along a leg, in yards
const float FLAT = 0.2f;             // how far the ground may be off the line between two points kept
// The mesh floats over the ground it was made from: its cells are 0.27 yards high, heights are
// rounded up to one, and Recast adds another. Against the client's own terrain, 19,972 points of
// random routes were 0.48 yards too high in the median.
const float LIFT = 0.4f;

const uint32_t FILE_MAGIC = 0x4d4d4150;
const uint32_t FILE_VERSION = 20;
const size_t FILE_HEAD = 56;

// Fresh memory is zero, so a search never starts from what an allocator left behind.
void* zeroed(size_t size, dtAllocHint) { return std::calloc(1, size ? size : 1); }
void release(void* p) { std::free(p); }
struct UseZeroed { UseZeroed() { dtAllocSetCustom(zeroed, release); } } use_zeroed;

// Tiles come and go for as long as the process runs. Whole pages from the system go back to it at
// once; an allocator might keep them.
unsigned char* tile_memory(size_t size) {
    void* p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    return p == MAP_FAILED ? nullptr : (unsigned char*)p;
}

void to_detour(const float* wow, float* out) { out[0] = wow[1]; out[1] = wow[2]; out[2] = wow[0]; }
void to_wow(const float* detour, float* out) { out[0] = detour[2]; out[1] = detour[0]; out[2] = detour[1]; }

bool in_world(const float* wow) {
    // Written so that a NaN fails it.
    return std::fabs(wow[0]) < WORLD && std::fabs(wow[1]) < WORLD && std::fabs(wow[2]) < DEEP;
}

// The terrain filter, plus the circles to keep out of (an agent's hostile mobs): a step whose
// middle or end lies in one costs `mult` times as much, so a route goes round when there is a fair
// way round and through when there is none. And only the tiles asked for: which others happen to be
// loaded must not change a route.
struct Filter final : public dtQueryFilter {
    float zones[MAX_ZONES * 3]; // Detour's x and z, and the radius squared
    int count = 0;
    float mult = 1.0f;
    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;

    bool inside(float x, float z) const {
        for (int i = 0; i < count; ++i) {
            const float dx = x - zones[i * 3], dz = z - zones[i * 3 + 1];
            if (dx * dx + dz * dz < zones[i * 3 + 2]) return true;
        }
        return false;
    }
    bool passFilter(const dtPolyRef ref, const dtMeshTile* tile, const dtPoly* poly) const override {
        const dtMeshHeader* h = tile->header;
        return h->x >= x0 && h->x <= x1 && h->y >= y0 && h->y <= y1 &&
               dtQueryFilter::passFilter(ref, tile, poly);
    }
    float getCost(const float* pa, const float* pb,
                  const dtPolyRef prevRef, const dtMeshTile* prevTile, const dtPoly* prevPoly,
                  const dtPolyRef curRef, const dtMeshTile* curTile, const dtPoly* curPoly,
                  const dtPolyRef nextRef, const dtMeshTile* nextTile, const dtPoly* nextPoly) const override {
        const float cost = dtQueryFilter::getCost(pa, pb, prevRef, prevTile, prevPoly, curRef, curTile, curPoly,
                                                  nextRef, nextTile, nextPoly);
        if (count && (inside((pa[0] + pb[0]) * 0.5f, (pa[2] + pb[2]) * 0.5f) || inside(pb[0], pb[2])))
            return cost * mult;
        return cost;
    }
};

// Why a tile is refused. nav.Damage in tiles.blood lists the same.
enum Damage : int32_t {
    SOUND = 0, NOT_A_TILE, OTHER_VERSION, CUT_SHORT, WRONG_PLACE, BAD_COUNTS, BAD_VERTEX, BAD_POLYGON,
    BAD_DETAIL, BAD_TREE, BAD_CONNECTION, NO_ROOM,
};

bool sane(const float* v, float limit) {
    return std::fabs(v[0]) <= limit && std::fabs(v[1]) <= limit && std::fabs(v[2]) <= limit;
}

// Everything Detour follows without looking: sizes, indexes, and numbers that aren't. What a tile
// says about its ground isn't judged, only whether reading it stays inside the tile and ends.
// `data` has 8-byte alignment.
Damage check(const unsigned char* data, size_t size, int x, int y) {
    if (size < sizeof(dtMeshHeader)) return CUT_SHORT;
    const dtMeshHeader& h = *(const dtMeshHeader*)data;
    if (h.magic != DT_NAVMESH_MAGIC) return NOT_A_TILE;
    if (h.version != DT_NAVMESH_VERSION) return OTHER_VERSION;
    if (h.x != x || h.y != y || h.layer != 0) return WRONG_PLACE;
    // Links hold 15 bits of a polygon's index, and a tile with none at all needs one link still.
    const int counts[] = {h.polyCount, h.vertCount, h.maxLinkCount, h.detailMeshCount, h.detailVertCount,
                          h.detailTriCount, h.bvNodeCount, h.offMeshConCount};
    for (int c : counts) if (c < 0) return BAD_COUNTS;
    if (h.polyCount > 0x7fff || h.vertCount > 0xffff || h.maxLinkCount < 1) return BAD_COUNTS;
    const size_t verts_at = sizeof(dtMeshHeader);
    const size_t polys_at = verts_at + (size_t)h.vertCount * 12;
    const size_t links_at = polys_at + (size_t)h.polyCount * sizeof(dtPoly);
    const size_t details_at = links_at + (size_t)h.maxLinkCount * sizeof(dtLink);
    const size_t detail_verts_at = details_at + (size_t)h.detailMeshCount * sizeof(dtPolyDetail);
    const size_t tris_at = detail_verts_at + (size_t)h.detailVertCount * 12;
    const size_t tree_at = tris_at + (size_t)h.detailTriCount * 4;
    const size_t cons_at = tree_at + (size_t)h.bvNodeCount * sizeof(dtBVNode);
    if (cons_at + (size_t)h.offMeshConCount * sizeof(dtOffMeshConnection) > size) return CUT_SHORT;

    if (!sane(h.bmin, DEEP) || !sane(h.bmax, DEEP) || !(h.bvQuantFactor > 0.0f && h.bvQuantFactor < 1000.0f) ||
        !(h.walkableClimb >= 0.0f && h.walkableClimb < 100.0f)) return BAD_VERTEX;
    // The tree's boxes count in 16 bits from the tile's corner.
    for (int k = 0; k < 3; ++k)
        if (!(h.bmax[k] >= h.bmin[k]) || (h.bmax[k] - h.bmin[k]) * h.bvQuantFactor > 65000.0f) return BAD_VERTEX;
    const float* verts = (const float*)(data + verts_at);
    for (int i = 0; i < h.vertCount; ++i) if (!sane(verts + i * 3, DEEP)) return BAD_VERTEX;
    const float* detail_verts = (const float*)(data + detail_verts_at);
    for (int i = 0; i < h.detailVertCount; ++i) if (!sane(detail_verts + i * 3, DEEP)) return BAD_VERTEX;

    const dtPoly* polys = (const dtPoly*)(data + polys_at);
    const dtPolyDetail* details = (const dtPolyDetail*)(data + details_at);
    const unsigned char* tris = data + tris_at;
    for (int i = 0; i < h.polyCount; ++i) {
        const dtPoly& p = polys[i];
        const bool ground = p.getType() == DT_POLYTYPE_GROUND;
        if (!ground && p.getType() != DT_POLYTYPE_OFFMESH_CONNECTION) return BAD_POLYGON;
        if (ground ? (p.vertCount < 3 || p.vertCount > DT_VERTS_PER_POLYGON) : p.vertCount != 2) return BAD_POLYGON;
        for (int j = 0; j < p.vertCount; ++j) {
            if (p.verts[j] >= h.vertCount) return BAD_POLYGON;
            if (p.neis[j] & DT_EXT_LINK) {
                if ((p.neis[j] & 0x7fff) > 7) return BAD_POLYGON;
            } else if (p.neis[j] > h.polyCount) {
                return BAD_POLYGON;
            }
        }
        if (!ground) continue;
        // Detour finds the nearest point of a polygon on its triangles' outer edges, and has none to
        // offer without one.
        if (i >= h.detailMeshCount) return BAD_DETAIL;
        const dtPolyDetail& d = details[i];
        if ((uint64_t)d.triBase + d.triCount > (uint64_t)h.detailTriCount) return BAD_DETAIL;
        bool edge = false;
        for (int k = 0; k < d.triCount; ++k) {
            const unsigned char* t = tris + ((size_t)d.triBase + k) * 4;
            for (int v = 0; v < 3; ++v)
                if (t[v] >= p.vertCount && (uint64_t)d.vertBase + (t[v] - p.vertCount) >= (uint64_t)h.detailVertCount)
                    return BAD_DETAIL;
            edge = edge || (t[3] & 0x15);
        }
        if (!edge) return BAD_DETAIL;
    }

    const dtBVNode* tree = (const dtBVNode*)(data + tree_at);
    for (int i = 0; i < h.bvNodeCount; ++i) {
        const int at = tree[i].i;
        if (at >= 0) {
            if (at >= h.polyCount || polys[at].getType() != DT_POLYTYPE_GROUND) return BAD_TREE;
        } else if (at < i - h.bvNodeCount) {
            return BAD_TREE; // jumps past the end; it always jumps forward
        }
    }
    const dtOffMeshConnection* cons = (const dtOffMeshConnection*)(data + cons_at);
    for (int i = 0; i < h.offMeshConCount; ++i) {
        const dtOffMeshConnection& c = cons[i];
        if (c.poly >= h.polyCount || polys[c.poly].getType() != DT_POLYTYPE_OFFMESH_CONNECTION ||
            !sane(c.pos, DEEP) || !sane(c.pos + 3, DEEP) || !(c.rad >= 0.0f && c.rad < 1000.0f)) return BAD_CONNECTION;
    }
    return SOUND;
}

} // namespace

struct NavMesh { dtNavMesh mesh; };

// Ask, Ends and Found in detour.blood have the same fields in the same order.
struct NavAsk {
    float from[3], to[3];       // WoW
    float level, tall;          // half the search box around each end, across and up
    int32_t gx0, gy0, gx1, gy1; // the server's grid cells to stay in, both ends included
    uint16_t include, exclude;  // terrain flags
    float water, avoid;         // what a yard costs in water, and inside a circle to avoid
};
struct NavEnds { uint64_t from_poly, to_poly; float from[3], to[3]; }; // on the mesh, in Detour's order
struct NavFound { uint32_t status, corners, ground, polys; };

struct NavFinder {
    dtNavMeshQuery query;
    Filter filter;
    dtPolyRef polys[MAX_POLYS];
    float corners[MAX_CORNERS * 3];
    float crossings[MAX_CROSSINGS * 3];
    dtPolyRef crossing_polys[MAX_CROSSINGS];
};

namespace {

// Detour's tile of a server grid cell. The server counts from the north-west corner down; Detour
// from the mesh's origin up.
void tile_of(const dtNavMesh& mesh, int gx, int gy, int* x, int* y) {
    const float middle[3] = {(31.5f - (float)gy) * GRID, 0.0f, (31.5f - (float)gx) * GRID};
    mesh.calcTileLoc(middle, x, y);
}

bool prepare(NavFinder* f, const NavMesh* m, const NavAsk* a, const float* zones, size_t floats) {
    // Allocates on the first call only; after that it just changes the mesh.
    if (dtStatusFailed(f->query.init(&m->mesh, 65535))) return false;
    f->filter.setIncludeFlags(a->include);
    f->filter.setExcludeFlags(a->exclude);
    f->filter.setAreaCost(8, a->water);
    f->filter.mult = a->avoid;
    f->filter.count = 0;
    for (size_t i = 0; i + 3 <= floats && f->filter.count < MAX_ZONES; i += 3) {
        float* z = f->filter.zones + f->filter.count * 3;
        z[0] = zones[i + 1];
        z[1] = zones[i];
        z[2] = zones[i + 2] * zones[i + 2];
        if (z[2] > 0.0f) f->filter.count++; // a NaN or an empty circle is no circle
    }
    int xa, ya, xb, yb;
    tile_of(m->mesh, a->gx0, a->gy0, &xa, &ya);
    tile_of(m->mesh, a->gx1, a->gy1, &xb, &yb);
    f->filter.x0 = dtMin(xa, xb);
    f->filter.x1 = dtMax(xa, xb);
    f->filter.y0 = dtMin(ya, yb);
    f->filter.y1 = dtMax(ya, yb);
    return true;
}

// The way over the ground, thinned: between two corners a point is kept only where the line past it
// would leave the ground by more than FLAT.
struct Profile {
    float* out;
    size_t room;
    uint8_t* wet;                        // for each point kept, whether the way to it is water
    size_t wet_room;
    bool in_water = false;               // whether the way at this moment is
    size_t count = 0;                    // points kept, or wanted when there is no more room
    float anchor[3] = {}, last[3] = {};  // the last point kept, and the last one seen after it
    float low = 0.0f, high = 0.0f;       // the slopes from the anchor that fit every point since
    bool any = false;                    // whether there is such a point

    Profile(float* o, size_t r, uint8_t* w, size_t wr) : out(o), room(r), wet(w), wet_room(wr) {}
    void keep(const float* p) {
        if (count < room) to_wow(p, out + count * 3);
        if (count < wet_room) wet[count] = in_water;
        count++;
        dtVcopy(anchor, p);
        any = false;
    }
    bool fits(const float* p) const {
        const float far = dtVdist2D(anchor, p), slope = (p[1] - anchor[1]) / far;
        return !any || (slope >= low && slope <= high);
    }
    // Gives the corner's index.
    uint32_t corner(const float* p) {
        if (dtVdist2D(anchor, p) > 0.01f && !fits(p)) keep(last);
        keep(p);
        return (uint32_t)(count - 1);
    }
    void add(const float* p) {
        if (dtVdist2D(anchor, p) < 0.01f) return;
        if (!fits(p)) keep(last);
        const float far = dtVdist2D(anchor, p);
        if (far < 0.01f) return;
        const float down = (p[1] - anchor[1] - FLAT) / far, up = (p[1] - anchor[1] + FLAT) / far;
        low = any ? dtMax(low, down) : down;
        high = any ? dtMin(high, up) : up;
        dtVcopy(last, p);
        any = true;
    }
};

// Where feet stand on polygon `ref` at `p`'s place.
void on_ground(const NavFinder* f, dtPolyRef ref, const float* p, float* out) {
    float found[3];
    dtVcopy(out, p);
    if (ref && dtStatusSucceed(f->query.closestPointOnPoly(ref, p, found, nullptr))) out[1] = found[1];
    out[1] -= LIFT;
}

bool is_water(const dtNavMesh& mesh, dtPolyRef ref) {
    unsigned short flags = 0;
    return ref && dtStatusSucceed(mesh.getPolyFlags(ref, &flags)) && (flags & 0x08);
}

// Fills `ground` with the way over the ground, and `marks` with where in it each corner is.
uint32_t follow_ground(NavFinder* f, const NavEnds* e, const float* end, int polys, int corners,
                       float* ground, size_t room, uint32_t* marks, size_t marks_room, uint8_t* wet, size_t wet_room,
                       const dtNavMesh& mesh) {
    int n = 0;
    f->query.findStraightPath(e->from, end, f->polys, polys, f->crossings, nullptr, f->crossing_polys, &n,
                              MAX_CROSSINGS, DT_STRAIGHTPATH_ALL_CROSSINGS);
    Profile way(ground, room, wet, wet_room);
    int corner = 0;
    float p[3];
    for (int i = 0; i < n && corner < corners; ++i) {
        const float* at = f->crossings + i * 3;
        // The last point's polygon is given as none: it is the one the route ends in.
        const dtPolyRef ref = f->crossing_polys[i] ? f->crossing_polys[i] : f->polys[polys - 1];
        on_ground(f, ref, at, p);
        if (dtVdistSqr(at, f->corners + corner * 3) < 1e-6f) {
            const uint32_t mark = way.corner(p);
            if ((size_t)corner < marks_room) marks[corner] = mark;
            corner++;
        } else if (is_water(mesh, ref) != way.in_water) {
            way.corner(p); // the shore
        } else {
            way.add(p);
        }
        way.in_water = is_water(mesh, ref);
        if (i + 1 == n) break;
        const float* next = at + 3;
        const float far = dtVdist2D(at, next);
        const int steps = dtMin(256, (int)(far / SAMPLE));
        for (int k = 1; k < steps; ++k) {
            float between[3];
            dtVlerp(between, at, next, (float)k / (float)steps);
            on_ground(f, ref, between, p);
            way.add(p);
        }
    }
    return corner == corners && way.count <= room ? (uint32_t)way.count : 0;
}

} // namespace

extern "C" {

// A mesh without tiles, from the 28 bytes of an .mmap file; null when they make no sense.
NavMesh* nav_mesh_new(const uint8_t* params, size_t len) {
    dtNavMeshParams p;
    if (len != sizeof p) return nullptr;
    std::memcpy(&p, params, sizeof p);
    // A map has 64 by 64 cells. The rest of what the header could ask for is only a waste of memory.
    if (!sane(p.orig, DEEP) || p.maxTiles < 1 || p.maxTiles > 8192 ||
        !(std::fabs(p.tileWidth - GRID) < 0.01f) || !(std::fabs(p.tileHeight - GRID) < 0.01f)) return nullptr;
    void* at = std::calloc(1, sizeof(NavMesh));
    if (!at) return nullptr;
    NavMesh* m = new (at) NavMesh();
    if (dtStatusFailed(m->mesh.init(&p))) {
        m->~NavMesh();
        std::free(m);
        return nullptr;
    }
    return m;
}

void nav_mesh_free(NavMesh* m) {
    if (!m) return;
    const dtNavMesh& mesh = m->mesh;
    for (int i = 0; i < mesh.getMaxTiles(); ++i) {
        const dtMeshTile* t = mesh.getTile(i);
        if (t->header) munmap(t->data, (size_t)t->dataSize);
    }
    m->~NavMesh();
    std::free(m);
}

// Adds the tile of a grid cell from its whole .mmtile file. Gives the tile's reference, or 0 and
// why. `steep` tells whether it has any steep ground.
uint64_t nav_tile_add(NavMesh* m, const uint8_t* file, size_t len, int32_t gx, int32_t gy, uint32_t* bytes,
                      uint32_t* steep, int32_t* why) {
    *bytes = 0;
    *steep = 0;
    uint32_t head[4]; // magic, Detour's version, the file's version, the tile's size
    if (len < FILE_HEAD) { *why = CUT_SHORT; return 0; }
    std::memcpy(head, file, sizeof head);
    if (head[0] != FILE_MAGIC) { *why = NOT_A_TILE; return 0; }
    if (head[2] != FILE_VERSION) { *why = OTHER_VERSION; return 0; }
    const size_t size = head[3];
    if (size > len - FILE_HEAD || size == 0 || size > 0x40000000) { *why = CUT_SHORT; return 0; }
    unsigned char* data = tile_memory(size);
    if (!data) { *why = NO_ROOM; return 0; }
    std::memcpy(data, file + FILE_HEAD, size);
    int x, y;
    tile_of(m->mesh, gx, gy, &x, &y);
    *why = check(data, size, x, y);
    dtTileRef ref = 0;
    // The tile isn't Detour's to free: see tile_memory.
    if (*why == SOUND && dtStatusFailed(m->mesh.addTile(data, (int)size, 0, 0, &ref))) { *why = NO_ROOM; ref = 0; }
    if (!ref) { munmap(data, size); return 0; }
    const dtMeshTile* tile = m->mesh.getTileByRef(ref);
    for (int i = 0; i < tile->header->polyCount; ++i) *steep |= (tile->polys[i].flags & 0x10) != 0;
    *bytes = (uint32_t)size;
    return ref;
}

void nav_tile_drop(NavMesh* m, uint64_t ref) {
    unsigned char* data = nullptr;
    int size = 0;
    if (dtStatusSucceed(m->mesh.removeTile(ref, &data, &size)) && data) munmap(data, (size_t)size);
}

// The search's memory: about 3 MB, once for all maps.
NavFinder* nav_finder_new(void) {
    void* at = std::calloc(1, sizeof(NavFinder));
    return at ? new (at) NavFinder() : nullptr;
}

void nav_finder_free(NavFinder* f) {
    if (!f) return;
    f->~NavFinder();
    std::free(f);
}

// The polygons nearest to both ends, inside the box. False when either has none.
bool nav_ends(NavFinder* f, const NavMesh* m, const NavAsk* a, NavEnds* e) {
    *e = NavEnds{};
    if (!in_world(a->from) || !in_world(a->to) || !prepare(f, m, a, nullptr, 0)) return false;
    const float half[3] = {a->level, a->tall, a->level};
    float from[3], to[3];
    to_detour(a->from, from);
    to_detour(a->to, to);
    if (dtStatusFailed(f->query.findNearestPoly(from, half, &f->filter, &e->from_poly, e->from)) || !e->from_poly)
        return false;
    return dtStatusSucceed(f->query.findNearestPoly(to, half, &f->filter, &e->to_poly, e->to)) && e->to_poly;
}

// findPath and findStraightPath between two ends that nav_ends found for the same question.
void nav_route(NavFinder* f, const NavMesh* m, const NavAsk* a, const NavEnds* e, const float* zones, size_t floats,
               float* corners, size_t corners_len, float* ground, size_t ground_len, uint32_t* marks,
               size_t marks_len, uint8_t* wet, size_t wet_len, NavFound* found) {
    *found = NavFound{};
    found->status = DT_FAILURE;
    if (!prepare(f, m, a, zones, floats)) return;
    int polys = 0;
    const dtStatus st = f->query.findPath(e->from_poly, e->to_poly, e->from, e->to, &f->filter, f->polys, &polys,
                                          MAX_POLYS);
    if (dtStatusFailed(st) || polys == 0) { found->status = st | DT_FAILURE; return; }
    float end[3];
    dtVcopy(end, e->to);
    // A route that falls short ends at the point of its last polygon nearest to the goal.
    if (f->polys[polys - 1] != e->to_poly) f->query.closestPointOnPoly(f->polys[polys - 1], e->to, end, nullptr);
    int n = 0;
    const int room = (int)dtMin((size_t)MAX_CORNERS, corners_len / 3);
    const dtStatus st2 = f->query.findStraightPath(e->from, end, f->polys, polys, f->corners, nullptr, nullptr, &n, room);
    for (int i = 0; i < n; ++i) to_wow(f->corners + i * 3, corners + i * 3);
    found->status = st2 | (st & DT_STATUS_DETAIL_MASK);
    found->corners = (uint32_t)n;
    found->polys = (uint32_t)polys;
    if (n > 0) found->ground = follow_ground(f, e, end, polys, n, ground, ground_len / 3, marks, marks_len, wet, wet_len, m->mesh);
}

// Where feet would stand on every floor at a->from's x and y, about a->tall up and down from its z.
// Gives how many.
uint32_t nav_floors(NavFinder* f, const NavMesh* m, const NavAsk* a, float* heights, size_t room) {
    struct Column final : public dtPolyQuery {
        const dtNavMeshQuery* query;
        float at[3];
        float* out;
        size_t room, count = 0;
        void process(const dtMeshTile*, dtPoly**, dtPolyRef* refs, int n) override {
            for (int i = 0; i < n; ++i) {
                float h;
                if (dtStatusFailed(query->getPolyHeight(refs[i], at, &h))) continue;
                if (count < room) out[count++] = h - LIFT;
            }
        }
    } column;
    if (!in_world(a->from) || !prepare(f, m, a, nullptr, 0)) return 0;
    column.query = &f->query;
    column.out = heights;
    column.room = room;
    to_detour(a->from, column.at);
    const float half[3] = {0.1f, a->tall, 0.1f};
    f->query.queryPolygons(column.at, half, &f->filter, &column);
    return (uint32_t)column.count;
}

} // extern "C"
