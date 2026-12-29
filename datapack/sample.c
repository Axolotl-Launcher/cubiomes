#include "climate.h"
#include <math.h>

typedef struct {
    const BiomeNoise *bn;
    int x, y, z;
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

static double compute(Sample *s, const Expression *e)
{
    double a = e->a ? evaluate(s, e->a) : 0;
    switch (e->op) {
    case VALUE: return e->low;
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
        double t = (coordinate * 4 - e->low) / (e->high - e->low);
        double from = e->data.gradient.from, to = e->data.gradient.to;
        return t <= 0 ? from : t >= 1 ? to : from + t * (to - from);
    }
    case SPLINE: return curve(s, e, (float)a);
    case FOLDED: return folded((float)a);
    case OFFSET: {
        float args[4] = {(float)a, (float)evaluate(s, e->b),
            (float)evaluate(s, e->data.folded), (float)evaluate(s, e->c)};
        // Keep the vanilla spline bias inside the replaceable offset node.
        return (getSpline(s->bn->sp, args) + 0.015F) - 83.0/160.0;
    }
    case DEPTH: {
        double gradient = 1.0 - s->y / 32.0;
        return (gradient > 1.5 ? 1.5 : gradient < -1.5 ? -1.5 : gradient) + a;
    }
    case SAMPLE: case SHIFT_X: case SHIFT_Z: case SHIFT_ALL: {
        const Sampler *sampler = &e->data.sampler;
        const DoublePerlinNoise *n = sampler->custom ?
            &sampler->custom->noise : &s->bn->climate[sampler->builtin];
        if (sampler->custom && !sampler->custom->octaves) return 0;
        double (*noise)(const DoublePerlinNoise *, double, double, double) =
            sampler->custom && sampler->custom->modern ? dpModernNoise : sampleDoublePerlin;
        if (e->op == SHIFT_X) return noise(n, s->x, 0, s->z) * 4;
        if (e->op == SHIFT_Z) return noise(n, s->z, s->x, 0) * 4;
        if (e->op == SHIFT_ALL) return noise(n, s->x, s->y, s->z) * 4;
        double x = (s->x * 4.0) * e->low + a;
        double y = (s->y * 4.0) * e->high + (e->b ? evaluate(s, e->b) : 0);
        double z = (s->z * 4.0) * e->low + (e->c ? evaluate(s, e->c) : 0);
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

void dpSampleClimate(const DataPack *dp, int64_t np[6], int x, int y, int z)
{
    Sample sample;
    sample.bn = &dp->generator.bn;
    sample.x = x;
    sample.y = y;
    sample.z = z;
    memset(sample.valid, 0, sizeof(sample.valid));
    for (int i = 0; i < 6; i++) {
        double value = evaluate(&sample, dp->climate->roots[i]);
        float bounded = value < -1000 ? -1000 : value > 1000 ? 1000 : (float)value;
        np[i] = (int64_t)(10000.0f * bounded);
    }
}
