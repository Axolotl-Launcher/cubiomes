#include "climate.h"
#include <math.h>
#include <stdlib.h>

typedef struct {
    const Generator *g;
    int x, y, z; // block coordinates, including non-quart slices
    uint64_t valid[DP_MAX_REFS/64];
    double cache[DP_MAX_REFS];
} Sample;

static double evaluate(Sample *s, const Expression *e);

static float curve(Sample *s, const Expression *e, float x)
{
    const Knot *p = e->data.spline.points;
    // Equal locations model a step. Upper bound chooses the last such knot.
    int lo = 0, hi = e->data.spline.count;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if (x < p[mid].location) hi = mid;
        else lo = mid+1;
    }
    if (lo == 0 || lo == e->data.spline.count) {
        const Knot *q = p + (lo ? lo-1 : 0);
        return (float)evaluate(s, q->value) + q->derivative * (x - q->location);
    }
    const Knot *a = p+lo-1, *b = p+lo;
    float span = b->location - a->location;
    float t = (x - a->location) / span;
    float u = evaluate(s, a->value), v = evaluate(s, b->value);
    float p0 = a->derivative * span - (v-u);
    float p1 = -b->derivative * span + (v-u);
    return (u + t * (v-u)) + t * (1-t) * (p0 + t * (p1-p0));
}

static inline float folded(float w)
{
    return -(fabsf(fabsf(w) - 0.6666667F) - 0.33333334F) * 3.0F;
}

// The vanilla island function samples eight-block cells, using Java integer
// division (towards zero) on the block position.
float getEndHeightNoise(const EndNoise *en, int x, int z, int range);

static double endIslands(const Generator *g, int x, int z)
{
    return (getEndHeightNoise(&g->en, x/8, z/8, 0) - 8.0) / 128.0;
}

// A slice changes the evaluation position. Sharing the caller's node cache
// here would substitute a value from the wrong altitude or column.
static double slice(const Sample *s, const Expression *e)
{
    Sample at;
    at.g = s->g;
    at.x = e->data.slice.axis == 'x' ? e->data.slice.at : s->x;
    at.y = e->data.slice.axis == 'y' ? e->data.slice.at : s->y;
    at.z = e->data.slice.axis == 'z' ? e->data.slice.at : s->z;
    memset(at.valid, 0, sizeof(at.valid));
    return evaluate(&at, e->b);
}

static double compute(Sample *s, const Expression *e)
{
    double a = e->a ? evaluate(s, e->a) : 0;
    switch (e->op) {
    case VALUE: return e->low;
    case END_ISLANDS: return endIslands(s->g, s->x, s->z);
    case OUTER_ISLANDS:
        // Outside this square the central island's contribution is already
        // clamped to its minimum. Inside it no outer island can contribute.
        if (abs(s->x) < 200 && abs(s->z) < 200) return -108.0/128.0;
        return endIslands(s->g, s->x, s->z);
    case Y_COORD: return s->y < -4064 ? -4064 : s->y > 4062 ? 4062 : s->y;
    case SLICE: return slice(s, e);
    case DISTANCE: {
        double dx = s->x - e->data.point[0], dy = s->y - e->data.point[1];
        double dz = s->z - e->data.point[2];
        return sqrt(dx*dx + dy*dy + dz*dz);
    }
    case ADD: return a + evaluate(s, e->b);
    case SUBTRACT: return a - evaluate(s, e->b);
    case DIVIDE: {
        double divisor = evaluate(s, e->b);
        return divisor ? a / divisor : 0;
    }
    case NEGATE: return -a;
    case INTERPOLATE: {
        if (a == 0) return evaluate(s, e->b);
        if (a == 1) return evaluate(s, e->c);
        double first = evaluate(s, e->b);
        return first + a * (evaluate(s, e->c) - first);
    }
    case INTERVAL: {
        int lo = 0, hi = e->data.intervals.count;
        while (lo < hi) {
            int mid = (lo+hi) >> 1;
            if (a < e->data.intervals.bounds[mid]) hi = mid;
            else lo = mid+1;
        }
        return evaluate(s, e->data.intervals.values[lo]);
    }
    case MUL: return a == 0 ? 0 : a * evaluate(s, e->b);
    case MINIMUM: return fmin(a, evaluate(s, e->b));
    case MAXIMUM: return fmax(a, evaluate(s, e->b));
    case CLAMP: return a < e->low ? e->low : a > e->high ? e->high : a;
    case RANGE: return evaluate(s, a >= e->low && a < e->high ? e->b : e->c);
    case ABSOLUTE: return fabs(a);
    case SQUARE: return a*a;
    case CUBE: return a*a*a;
    case HALF_NEG: return a < 0 ? a*0.5 : a;
    case QUARTER_NEG: return a < 0 ? a*0.25 : a;
    case SQUEEZE:
        a = a < -1 ? -1 : a > 1 ? 1 : a;
        return a/2 - a*a*a/24;
    case GRADIENT: {
        int axis = e->data.gradient.axis;
        int coordinate = axis == 'x' ? s->x : axis == 'z' ? s->z : s->y;
        double t = (coordinate - e->low) / (e->high - e->low);
        double from = e->data.gradient.from, to = e->data.gradient.to;
        return t <= 0 ? from : t >= 1 ? to : from + t * (to - from);
    }
    case SPLINE: return curve(s, e, (float)a);
    case FOLDED: return folded((float)a);
    case OFFSET: {
        float args[4] = {(float)a, (float)evaluate(s, e->b),
            (float)evaluate(s, e->data.folded), (float)evaluate(s, e->c)};
        // Keep the vanilla spline bias inside the replaceable offset node.
        return (getSpline(s->g->bn.sp, args) + 0.015F) - 83.0/160.0;
    }
    case DEPTH: {
        double gradient = 1.0 - s->y / 128.0;
        return (gradient > 1.5 ? 1.5 : gradient < -1.5 ? -1.5 : gradient) + a;
    }
    case SAMPLE: case SHIFT_X: case SHIFT_Z: case SHIFT_ALL: {
        const Sampler *sampler = &e->data.sampler;
        if (sampler->builtin == ZERO_SHIFT) return 0;
        const DoublePerlinNoise *n;
        if (sampler->custom) n = &sampler->custom->noise;
        else if (sampler->builtin == NETHER_TEMPERATURE) n = &s->g->nn.temperature;
        else if (sampler->builtin == NETHER_VEGETATION) n = &s->g->nn.humidity;
        else n = &s->g->bn.climate[sampler->builtin];
        if (sampler->custom && !sampler->custom->octaves) return 0;
        double (*noise)(const DoublePerlinNoise *, double, double, double) =
            sampler->custom && sampler->custom->modern ? dpModernNoise : dpLegacyNoise;
        if (e->op == SHIFT_X) return noise(n, s->x*0.25, 0, s->z*0.25) * 4;
        if (e->op == SHIFT_Z) return noise(n, s->z*0.25, s->x*0.25, 0) * 4;
        if (e->op == SHIFT_ALL) return noise(n, s->x*0.25, s->y*0.25, s->z*0.25) * 4;
        double x = s->x * e->low + a;
        double y = s->y * e->high + (e->b ? evaluate(s, e->b) : 0);
        double z = s->z * e->low + (e->c ? evaluate(s, e->c) : 0);
        return noise(n, x, y, z);
    }
    }
    return 0;
}

static double evaluate(Sample *s, const Expression *e)
{
    unsigned id = (unsigned)e->cache - 1;
    uint64_t bit = UINT64_C(1) << (id & 63);
    if (e->cache && (s->valid[id >> 6] & bit)) return s->cache[id];
    double v = compute(s, e);
    // Density graphs are untrusted. Bound inputs to later noise and integer
    // conversions even after pathological chains of products and splines.
    if (!isfinite(v)) v = 0;
    if (v > 1000000) v = 1000000;
    if (v < -1000000) v = -1000000;
    if (e->cache) {
        s->cache[id] = v;
        s->valid[id >> 6] |= bit;
    }
    return v;
}

static double vanillaAxis(const Generator *g, int i, int x, int z)
{
    if (g->dim == DIM_NETHER && i < 2) {
        const DoublePerlinNoise *n = i ? &g->nn.humidity : &g->nn.temperature;
        return sampleDoublePerlin(n, x, 0, z);
    }
    if (g->dim == DIM_END && i == NP_EROSION) return endIslands(g, x*4, z*4);
    return 0;
}

void dpSampleClimate(const DataPack *dp, int64_t np[6], int x, int y, int z)
{
    Sample sample;
    sample.g = &dp->generator;
    sample.x = x * 4;
    sample.y = y * 4;
    sample.z = z * 4;
    memset(sample.valid, 0, sizeof(sample.valid));
    const Climate *c = dp->source[sample.g->dim+1].climate;
    for (int i = 0; i < 6; i++) {
        const Expression *root = c ? c->roots[i] : NULL;
        double value = root ? evaluate(&sample, root) : vanillaAxis(sample.g, i, x, z);
        float bounded = value < -1000 ? -1000 : value > 1000 ? 1000 : (float)value;
        np[i] = (int64_t)(10000.0f * bounded);
    }
}

// The normal End source samples only erosion at each chunk's center. Its
// central disk and threshold comparisons are independent of multi_noise.
int dpEndBiome(const DataPack *dp, int x, int y, int z)
{
    int64_t cx = x >> 2, cz = z >> 2;
    if (cx*cx + cz*cz <= 4096) return the_end;
    Sample s;
    s.g = &dp->generator;
    s.x = (int)cx * 16 + 8;
    s.y = y * 4;
    s.z = (int)cz * 16 + 8;
    memset(s.valid, 0, sizeof(s.valid));
    double erosion = evaluate(&s, dp->source[DIM_END+1].climate->roots[NP_EROSION]);
    if (erosion > 0.25) return end_highlands;
    if (erosion >= -0.0625) return end_midlands;
    return erosion < -0.21875 ? small_end_islands : end_barrens;
}

// A block can select one of eight nearby quart cells. A horizontal row spans
// two quart Z rows and two quart Y layers. Keep those four strips, including
// the extra X cell on the right, instead of recomputing a climate graph for
// every block. Zero in the cache means "not sampled", so biome 255 fits too.
static int fineSlice(const DataPack *dp, int *out, int x, int y, int z, int sx, int sz, int step)
{
    int left = (x-2) >> 2;
    int columns = ((x + (sx-1)*step - 2) >> 2) - left + 2;
    uint16_t *cache = calloc((size_t)columns * 4, sizeof(*cache));
    if (!cache) return 0;
    int previous = (z-2) >> 2;
    for (int j = 0; j < sz; j++) {
        int bz = z + j*step;
        int row = (bz-2) >> 2;
        if (row != previous) {
            // The old lower row now holds the new upper one.
            memset(cache + (previous & 1) * 2 * columns, 0, 2 * columns * sizeof(*cache));
            previous = row;
        }
        for (int i = 0; i < sx; i++) {
            int qx, qy, qz;
            voronoiAccess3D(dp->generator.sha, x+i*step, y, bz, &qx, &qy, &qz);
            int strip = (qz & 1) * 2 + (qy & 1);
            uint16_t *cell = cache + strip*columns + (qx-left);
            if (!*cell) {
                int id = getDataPackBiomeAt(dp, 4, qx, qy, qz);
                if ((unsigned)id >= 256) {
                    free(cache);
                    return 0;
                }
                *cell = (uint16_t)(id+1);
            }
            *out++ = *cell-1;
        }
    }
    free(cache);
    return 1;
}

int sampleDataPackSlice(const DataPack *dp, int *out, int x, int y, int z, int sx, int sz, int step)
{
    if (!dp || !dp->ready || !out || sx < 1 || sz < 1 || step < 1 ||
        y < -32768 || y > 32767 || (size_t)sx > SIZE_MAX / sizeof(*out) / sz) return 0;
    int64_t x0 = (int64_t)x * step + step/2, z0 = (int64_t)z * step + step/2;
    if (x0 < -31000000 || z0 < -31000000 ||
        x0 + (int64_t)(sx-1)*step > 31000000 || z0 + (int64_t)(sz-1)*step > 31000000)
        return 0;
    int fixed = dp->source[dp->generator.dim+1].fixed;
    if (fixed != none) {
        for (size_t n = (size_t)sx * sz; n; n--) *out++ = fixed;
        return 1;
    }
    if (step < 4) return fineSlice(dp, out, (int)x0, y, (int)z0, sx, sz, step);
    for (int j = 0; j < sz; j++) {
        for (int i = 0; i < sx; i++) {
            int id = getDataPackBiomeAt(dp, 1, (int)x0+i*step, y, (int)z0+j*step);
            if ((unsigned)id >= 256) return 0;
            *out++ = id;
        }
    }
    return 1;
}
