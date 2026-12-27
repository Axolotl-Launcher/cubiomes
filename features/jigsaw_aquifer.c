// WORLD_SURFACE_WG counts both fluids and the solid barriers between them.
// In particular a cave open to the sky can be dry well below sea level.
#include "jigsaw_surface.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>

static void initAquifer(JgSurface *s)
{
    static const double amp[] = {1};
    Xoroshiro rnd;
    xSetSeed(&rnd, s->noise.g.seed);
    uint64_t lo = xNextLong(&rnd);
    uint64_t hi = xNextLong(&rnd);
    // Positional factory and the three named aquifer noises, using the
    // resource identifier hashes in the same way as initTerrainNoise.
    rnd = (Xoroshiro){lo ^ 0x7bb15cc403c6ace6, hi ^ 0x0bdd56bc9d232691};
    s->aquifer.lo = xNextLong(&rnd);
    s->aquifer.hi = xNextLong(&rnd);
    rnd = (Xoroshiro){lo ^ 0xe170fda6c51d093f, hi ^ 0x134f3e4bc3f40b0c};
    xDoublePerlinInit(&s->barrier, &rnd, s->octaves, amp, -3, 1, -1);
    rnd = (Xoroshiro){lo ^ 0x1b5d4f85fdc2d89e, hi ^ 0x22c7e3e611bf67c6};
    xDoublePerlinInit(&s->floodedness, &rnd, s->octaves + 2, amp, -7, 1, -1);
    rnd = (Xoroshiro){lo ^ 0x08f136f47cd9aaa2, hi ^ 0x3666182f5fa0ac6f};
    xDoublePerlinInit(&s->spread, &rnd, s->octaves + 4, amp, -5, 1, -1);
    s->initialized = 1;
}

static int preliminary(JgSurface *s, int x, int z)
{
    x &= ~3;
    z &= ~3;
    JgLevel *entry = &s->levels[(x >> 2) & 31][(z >> 2) & 31];
    if (!entry->ready || entry->x != x || entry->z != z) {
        int level = samplePreliminarySurfaceLevel(&s->noise, x, z);
        *entry = (JgLevel){x, z, level, 1};
    }
    return entry->level;
}

int jigsawFluidCeiling(JgSurface *s, int x, int z)
{
    if (!s->initialized)
        initAquifer(s);
    // A site is at most nine blocks from its cell origin. Fluid level is
    // bounded by sea level or the minimum preliminary surface at that site.
    int high = 63;
    int x0 = (x - 5) & ~15, z0 = (z - 5) & ~15;
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++)
            for (int dx = 0; dx <= 8; dx += 4)
                for (int dz = 0; dz <= 8; dz += 4) {
                    int y = preliminary(s, x0 + 16 * i + dx, z0 + 16 * j + dz);
                    if (y > high)
                        high = y;
                }
    return high + 4; // above this the barrier pressure is always negative
}

static int fluidLevel(JgSurface *s, int x, int y, int z)
{
    int low = INT_MAX, wet = 0;
    static const int offsets[][2] = {
        {0,0}, {-2,-1}, {-1,-1}, {0,-1}, {1,-1}, {-3,0}, {-2,0},
        {-1,0}, {1,0}, {-2,1}, {-1,1}, {0,1}, {1,1}
    };
    for (size_t i = 0; i < sizeof(offsets) / sizeof(*offsets); i++) {
        int h = preliminary(s, x + offsets[i][0] * 16, z + offsets[i][1] * 16);
        if (!i && y - 12 > h + 8)
            return 63;
        if (h + 8 < 63) {
            if (y + 12 > h + 8)
                return 63;
            if (!i)
                wet = 1;
        }
        if (h < low)
            low = h;
    }
    if (s->noise.g.mc >= MC_1_19_2) {
        float np[4];
        sampleNoiseParameters(&s->noise.g.bn, x >> 2, z >> 2, np);
        double depth = getSpline(s->noise.g.bn.sp, np) - 0.50375f + (128 - y) / 128.0;
        if (np[1] < -0.225 && depth > 0.9)
            return -32512;
    }
    double near = wet ? clamp(1 - (low + 8 - y) / 64.0, 0, 1) : 0;
    double flood = sampleDoublePerlin(&s->floodedness, x, y * 0.67, z);
    if (flood > 0.8 - 1.1 * near)
        return 63;
    if (flood <= 0.4 - 1.2 * near)
        return -32512;
    int band = floordiv(y, 40);
    double spread = sampleDoublePerlin(&s->spread, x >> 4, band * (5.0 / 7), z >> 4);
    int level = band * 40 + 20 + 3 * (int)floor(10 * spread / 3);
    return level < low ? level : low;
}

static JgAquifer *site(JgSurface *s, int gx, int gy, int gz)
{
    JgAquifer *a = &s->cells[gx & 7][gy & 7][gz & 7];
    if (!a->ready || a->gx != gx || a->gy != gy || a->gz != gz) {
        Xoroshiro rnd = xAtPos(s->aquifer, gx, gy, gz);
        int x = gx * 16 + xNextInt(&rnd, 10);
        int y = gy * 12 + xNextInt(&rnd, 9);
        int z = gz * 16 + xNextInt(&rnd, 10);
        *a = (JgAquifer){gx, gy, gz, x, y, z, INT_MIN, 1};
    }
    return a;
}

static int level(JgSurface *s, JgAquifer *a)
{
    if (a->level == INT_MIN)
        a->level = fluidLevel(s, a->x, a->y, a->z);
    return a->level;
}

static double pressure(const JgSurface *s, int x, int y, int z, int a, int b)
{
    if (a == b)
        return 0;
    double mid = (a + b) * 0.5;
    double dy = y + 0.5 - mid;
    double gap = abs(a - b) * 0.5 - fabs(dy);
    if (dy > 0)
        gap /= gap > 0 ? 1.5 : 2.5;
    else {
        gap += 3;
        gap /= gap > 0 ? 3 : 10;
    }
    if (fabs(gap) <= 2)
        gap += sampleDoublePerlin(&s->barrier, x, y * 0.5, z);
    return 2 * gap;
}

int jigsawAquifer(JgSurface *s, int x, int y, int z, double density)
{
    // Select nearest sites in vanilla tie order. Only three can contribute
    // to the block state. A fourth is used only for scheduled fluid updates.
    int gx = (x - 5) >> 4, gy = floordiv(y + 1, 12), gz = (z - 5) >> 4;
    JgAquifer *best[3] = {NULL, NULL, NULL};
    int dist[3] = {INT_MAX, INT_MAX, INT_MAX};
    for (int i = 0; i <= 1; i++) {
        for (int j = -1; j <= 1; j++) {
            for (int k = 0; k <= 1; k++) {
                JgAquifer *a = site(s, gx + i, gy + j, gz + k);
                int dx = a->x - x, dy = a->y - y, dz = a->z - z;
                int d = dx * dx + dy * dy + dz * dz;
                for (int l = 0; l < 3 && a; l++) {
                    if (d <= dist[l]) {
                        JgAquifer *tmp = best[l];
                        int t = dist[l];
                        best[l] = a;
                        dist[l] = d;
                        a = tmp;
                        d = t;
                    }
                }
            }
        }
    }
    int a = level(s, best[0]);
    if (y < a || y < -54)
        return 1;
    double ab = 1 - (dist[1] - dist[0]) / 25.0;
    if (ab <= 0)
        return 0;
    int b = level(s, best[1]);
    if (density + ab * pressure(s, x, y, z, a, b) > 0)
        return 1;
    double bc = 1 - (dist[2] - dist[1]) / 25.0;
    if (bc <= 0)
        return 0;
    int c = level(s, best[2]);
    double ac = 1 - (dist[2] - dist[0]) / 25.0;
    return (ac > 0 && density + ab * ac * pressure(s, x, y, z, a, c) > 0) ||
           density + ab * bc * pressure(s, x, y, z, b, c) > 0;
}
