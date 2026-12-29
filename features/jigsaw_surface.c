#include "jigsaw_surface.h"

#include <math.h>
#include <string.h>

// Keep the sampler private to the calling thread. Generator stays ABI-compatible
// and the noise objects, which contain internal pointers, never move.
JgSurface *layoutSurface(int mc, uint32_t flags, uint64_t seed)
{
    static _Thread_local JgSurface surface;
    const Generator *g = &surface.noise.g;
    if (g->mc != mc || g->flags != flags || g->seed != seed) {
        memset(&surface, 0, sizeof(surface));
        setupTerrainNoise(&surface.noise, mc, flags);
        initTerrainNoise(&surface.noise, seed, DIM_OVERWORLD);
    }
    return &surface;
}

// The general terrain sampler combines the cave density and the noodle
// channels at cell corners. For WORLD_SURFACE_WG the individual channels
// have to be interpolated *before* applying min, abs and the final squeeze.
// A one-block error can change a village collision and every later RNG draw.
static JgColumn *column(JgSurface *s, int cx, int cz)
{
    JgColumn *c = &s->cache[cx & 15][cz & 15];
    if (c->ready && c->x == cx && c->z == cz)
        return c;
    c->ready = 1;
    c->x = cx;
    c->z = cz;
    const TerrainNoise *noise = &s->noise;
    if (noise->g.mc < MC_1_18) {
        sampleNoiseColumn(noise, cx, cz, 0, 32, c->density);
        return c;
    }
    float params[4];
    sampleNoiseParameters(&noise->g.bn, cx, cz, params);
    c->depth = getSpline(noise->g.bn.sp, params) - 0.50375f;
    c->factor = getSpline(noise->factorSpline, params);
    c->jagged = getSpline(noise->jaggednessSpline, params);
    if (c->jagged != 0.0) {
        double v = sampleDoublePerlin(&noise->noises[OTP_JAGGED], cx * 6000.0, 0, cz * 6000.0);
        c->jagged *= v < 0.0 ? v / 2 : v;
    }
    c->sampled = c->finished = 0;
    return c;
}

static double slope(const TerrainNoise *noise, JgColumn *c, int i)
{
    uint64_t bit = 1ULL << i;
    if (!(c->sampled & bit)) {
        c->slope[i] = sampleSlopedCheese(noise, c->x * 4, i * 8 - 64, c->z * 4,
                                         c->depth, c->factor, c->jagged);
        c->sampled |= bit;
    }
    return c->slope[i];
}

// Above the fluid ceiling a non-positive slope cannot become solid after
// the min with cave entrances. The 16 weighted octaves of base 3D noise
// have total weight < 1 and each Perlin gradient spans two axes. Leave
// headroom for rounding. This bound is used only for rejection, never as
// a substitute for a corner value in the final interpolation.
static int canBeSolid(const TerrainNoise *noise, JgColumn *c, int i)
{
    double depth = c->depth + (1.5 - i / 16.0) + c->jagged;
    return depth * c->factor > -2.01 && slope(noise, c, i) > 0;
}

static double densityAt(const TerrainNoise *noise, JgColumn *c, int i)
{
    uint64_t bit = 1ULL << i;
    if (!(c->finished & bit)) {
        int x = c->x * 4, y = i * 8 - 64, z = c->z * 4;
        double roughness = sampleSpaghettiRoughness(noise, x, y, z);
        double entrances = sampleEntrances(noise, x, y, z, roughness);
        double v = slope(noise, c, i);
        double value = v < 1.5625 ? fmin(v, 5 * entrances)
                : sampleUnderground(noise, x, y, z, roughness, entrances, v);
        if (y < -40)
            value = lerp((y + 64) / 24.0, 0.1171875, value);
        c->density[i] = y <= 240 ? value : lerp(0.5, -0.078125, value);
        c->finished |= bit;
    }
    return c->density[i];
}

static double plane(const TerrainNoise *noise, JgColumn *corners[4], int i, double dx, double dz)
{
    double a = densityAt(noise, corners[0], i);
    if (dx)
        a = lerp(dx, a, densityAt(noise, corners[1], i));
    if (!dz)
        return a;
    double b = densityAt(noise, corners[2], i);
    if (dx)
        b = lerp(dx, b, densityAt(noise, corners[3], i));
    return lerp(dz, a, b);
}

static double channel(const TerrainNoise *noise, int type, int x, int y, int z)
{
    const DoublePerlinNoise *dp = &noise->noises[type];
    double scale = type == OTP_NOODLE_RIDGE_A || type == OTP_NOODLE_RIDGE_B ? 8.0 / 3 : 1;
    double values[8];
    for (int i = 0; i < 8; i++) {
        int px = (x & ~3) + (i & 1) * 4;
        int py = (y & ~7) + (i & 2) * 4;
        int pz = (z & ~3) + (i & 4);
        values[i] = sampleDoublePerlin(dp, px * scale, py * scale, pz * scale);
    }
    return lerp3((x & 3) * 0.25, (y & 7) * 0.125, (z & 3) * 0.25,
            values[0], values[1], values[2], values[3],
            values[4], values[5], values[6], values[7]);
}

static double noodle(const TerrainNoise *noise, int x, int y, int z)
{
    if (channel(noise, OTP_NOODLE, x, y, z) < 0)
        return 64;
    double thickness = 0.075 + 0.025 * channel(noise, OTP_NOODLE_THICKNESS, x, y, z);
    double a = channel(noise, OTP_NOODLE_RIDGE_A, x, y, z);
    double b = channel(noise, OTP_NOODLE_RIDGE_B, x, y, z);
    return 1.5 * fmax(fabs(a), fabs(b)) - thickness;
}

int jigsawSurfaceY(JgSurface *s, int x, int z)
{
    int cx = x >> 2, cz = z >> 2;
    double dx = (x & 3) * 0.25, dz = (z & 3) * 0.25;
    if (s->noise.g.mc < MC_1_18) {
        const double *d00 = column(s, cx, cz)->density;
        const double *d01 = column(s, cx, cz + 1)->density;
        const double *d10 = column(s, cx + 1, cz)->density;
        const double *d11 = column(s, cx + 1, cz + 1)->density;
        int y = generateColumn(NULL, d00, d01, d10, d11, 0, 32, 8, dx, dz,
                               INTERP_PRE_1_18, 0, 1);
        return y > 63 ? y : 63;
    }
    JgColumn *corners[] = {
        column(s, cx, cz), dx ? column(s, cx + 1, cz) : NULL,
        dz ? column(s, cx, cz + 1) : NULL, dx && dz ? column(s, cx + 1, cz + 1) : NULL
    };
    int ceiling = jigsawFluidCeiling(s, x, z);
    int skipped = 0;
    double upper = -0.078125;
    for (int i = 39; i >= 1; i--) {
        int bottom = i * 8 - 64;
        if (bottom > ceiling && upper <= 0) {
            int k = 0;
            for (; k < 4; k++)
                if (corners[k] && canBeSolid(&s->noise, corners[k], i))
                    break;
            if (k == 4) {
                skipped = 1;
                continue;
            }
        }
        if (skipped) {
            upper = plane(&s->noise, corners, i + 1, dx, dz);
            skipped = 0;
        }
        double lower = plane(&s->noise, corners, i, dx, dz);
        if (upper > 0 || lower > 0 || bottom <= ceiling) {
            for (int j = 7; j >= 0; j--) {
                int y = bottom + j;
                double v = lerp(j * 0.125, lower, upper);
                if (v <= 0 && y > ceiling)
                    continue;
                double f = clamp(0.64 * v, -1, 1);
                double density = f * 0.5 - f * f * f / 24;
                if (density > -0.15)
                    density = fmin(density, noodle(&s->noise, x, y, z));
                if (density > 0 || (y <= ceiling && jigsawAquifer(s, x, y, z, density)))
                    return y + 1;
            }
        }
        upper = lower;
    }
    return -54;
}
