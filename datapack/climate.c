#include "climate.h"
#include <math.h>
#include <stdio.h>

// Fold vanilla references into reusable nodes. Only the six biome router
// outputs are compiled. An ore or final-density graph is never evaluated.
enum {
    TEMP, VEGETATION, CONTINENTS, EROSION, DEPTH_FN, RIDGES,
    RIDGES_FOLDED, OFFSET_FN, SHIFT_X_FN, SHIFT_Z_FN, STANDARD_COUNT
};
static const char *paths[STANDARD_COUNT] = {
    "temperature", "vegetation", "continents", "erosion", "depth", "ridges",
    "ridges_folded", "offset", "shift_x", "shift_z"
};

static Expression *expression(Builder *b, const cJSON *v, int depth);
static Expression *reference(Builder *b, const char *name, int depth);

static Expression *invalid(Builder *b, const char *reason, const char *name)
{
    dpFail(b, reason, name);
    return NULL;
}

static Expression *node(Builder *b, Operation op)
{
    if (++b->climate->nodes > DP_MAX_NODES)
        return invalid(b, "Too many density function nodes", NULL);
    Expression *e = dpAlloc(b, 1, sizeof(*e));
    if (e) e->op = op;
    return e;
}

static int large(const Builder *b)
{
    return b->dimension == DIM_OVERWORLD && (b->pack->flags & LARGE_BIOMES);
}

static void pathOf(const Builder *b, int i, char name[DP_ID])
{
    const char *prefix = large(b) ? "overworld_large_biomes/" : "overworld/";
    if (i == RIDGES || i == RIDGES_FOLDED) prefix = "overworld/";
    if (i == SHIFT_X_FN || i == SHIFT_Z_FN) prefix = "";
    snprintf(name, DP_ID, "minecraft:%s%s", prefix, paths[i]);
}

static Expression *standard(Builder *b, int i, int depth)
{
    char name[DP_ID];
    pathOf(b, i, name);
    return reference(b, name, depth+1);
}

static Expression *builtin(Builder *b, int i, int depth)
{
    Expression *e = node(b, SAMPLE);
    if (!e) return NULL;
    switch (i) {
    case DEPTH_FN:
        e->op = DEPTH;
        e->a = standard(b, OFFSET_FN, depth);
        break;
    case OFFSET_FN:
        e->op = OFFSET;
        e->a = standard(b, CONTINENTS, depth);
        e->b = standard(b, EROSION, depth);
        e->c = standard(b, RIDGES, depth);
        e->data.folded = standard(b, RIDGES_FOLDED, depth);
        break;
    case RIDGES_FOLDED:
        e->op = FOLDED;
        e->a = standard(b, RIDGES, depth);
        break;
    case SHIFT_X_FN:
    case SHIFT_Z_FN:
        e->op = i == SHIFT_X_FN ? SHIFT_X : SHIFT_Z;
        dpNoise(b, &e->data.sampler, "offset");
        break;
    default: {
        static const char *names[] = {
            "temperature", "vegetation", "continentalness", "erosion", NULL, "ridge"
        };
        char name[DP_ID];
        snprintf(name, sizeof(name), "%s%s", names[i],
            i < DEPTH_FN && large(b) ? "_large" : "");
        e->low = 0.25;
        e->a = standard(b, SHIFT_X_FN, depth);
        e->c = standard(b, SHIFT_Z_FN, depth);
        dpNoise(b, &e->data.sampler, name);
        break;
    }
    }
    return b->failed ? NULL : e;
}

static Expression *reference(Builder *b, const char *name, int depth)
{
    if (b->failed) return NULL;
    if (depth >= DP_MAX_DEPTH) return invalid(b, "Density graph too deep", name);
    Climate *c = b->climate;
    Resource *r = dpGet(b, DP_REG_DENSITY, name);
    Expression *e;
    if (r) {
        if (r->busy) return invalid(b, "Circular density function", name);
        if (r->compiled) return r->compiled;
        r->busy = 1;
        e = expression(b, r->json, depth+1);
        r->busy = 0;
        r->compiled = e;
    } else {
        char id[DP_ID];
        int i;
        for (i = 0; i < STANDARD_COUNT; i++) {
            pathOf(b, i, id);
            if (vanilla(name, id+10)) break;
        }
        if (vanilla(name, "y")) return node(b, Y_COORD);
        if (vanilla(name, "zero")) return node(b, VALUE);
        if (b->dimension == DIM_END && vanilla(name, "end/islands"))
            return node(b, END_ISLANDS);
        if (i == STANDARD_COUNT)
            return invalid(b, "Unknown climate density function", name);
        if (c->standard[i]) return c->standard[i];
        c->standard[i] = e = builtin(b, i, depth);
    }
    if (e && !e->cache) {
        if (c->refs == DP_MAX_REFS)
            return invalid(b, "Too many density references", name);
        e->cache = ++c->refs;
    }
    return e;
}

static int number(const cJSON *obj, const char *fieldName, double *out)
{
    return dpNumber(field(obj, fieldName), 1000000, out);
}

static Expression *spline(Builder *b, const cJSON *obj, int depth)
{
    if (b->failed) return NULL;
    if (depth >= DP_MAX_DEPTH) return invalid(b, "Spline too deep", NULL);
    Expression *e = node(b, SPLINE);
    if (!e) return NULL;
    e->a = expression(b, field(obj, "coordinate"), depth+1);
    const cJSON *points = field(obj, "points"), *p;
    int n = cJSON_GetArraySize(points);
    if (!cJSON_IsArray(points) || !n || (b->climate->knots += n) > DP_MAX_KNOTS)
        return invalid(b, "Invalid spline size", NULL);
    e->data.spline.count = n;
    Knot *knots = e->data.spline.points = dpAlloc(b, n, sizeof(*knots));
    if (!knots) return NULL;
    int i = 0;
    cJSON_ArrayForEach(p, points) {
        double loc, der;
        if (!number(p, "location", &loc) || !number(p, "derivative", &der) ||
            (i && (float)loc < knots[i-1].location))
            return invalid(b, "Invalid spline control point", NULL);
        knots[i].location = (float)loc;
        knots[i].derivative = (float)der;
        const cJSON *value = field(p, "value");
        knots[i].value = cJSON_IsObject(value) ? spline(b, value, depth+1) :
            expression(b, value, depth+1);
        if (!knots[i].value) return NULL;
        i++;
    }
    return e;
}

static const cJSON *input(const cJSON *v, const char *name, const char *previous)
{
    const cJSON *part = field(v, name);
    return part ? part : field(v, previous);
}

static int intervals(Builder *b, Expression *e, const cJSON *v, int depth)
{
    const cJSON *bounds = field(v, "thresholds"), *values = field(v, "functions"), *item;
    int count = cJSON_GetArraySize(bounds);
    if (!cJSON_IsArray(bounds) || count < 1 || count > 1024 ||
        !cJSON_IsArray(values) || cJSON_GetArraySize(values) != count+1)
        return dpFail(b, "Invalid density intervals", NULL);
    double *limits = dpAlloc(b, count, sizeof(*limits));
    Expression **options = dpAlloc(b, count+1, sizeof(*options));
    if (!limits || !options) return 0;
    int i = 0;
    cJSON_ArrayForEach(item, bounds) {
        if (!dpNumber(item, 1000000, limits+i) || (i && limits[i] <= limits[i-1]))
            return dpFail(b, "Invalid density threshold", NULL);
        i++;
    }
    i = 0;
    cJSON_ArrayForEach(item, values) {
        options[i] = expression(b, item, depth+1);
        if (!options[i++]) return 0;
    }
    e->data.intervals.bounds = limits;
    e->data.intervals.values = options;
    e->data.intervals.count = count;
    return 1;
}

static Expression *expression(Builder *b, const cJSON *v, int depth)
{
    static const struct { const char *name; Operation op; } operations[] = {
        {"add", ADD}, {"sub", SUBTRACT}, {"mul", MUL}, {"div", DIVIDE},
        {"lerp", INTERPOLATE}, {"interval_select", INTERVAL}, {"negate", NEGATE},
        {"slice", SLICE}, {"distance_to_point", DISTANCE}, {"gradient", GRADIENT}, {"min", MINIMUM}, {"max", MAXIMUM},
        {"abs", ABSOLUTE}, {"square", SQUARE}, {"cube", CUBE},
        {"half_negative", HALF_NEG}, {"quarter_negative", QUARTER_NEG},
        {"squeeze", SQUEEZE}, {"clamp", CLAMP}, {"range_choice", RANGE},
        {"y_clamped_gradient", GRADIENT}, {"noise", SAMPLE}, {"shifted_noise", SAMPLE},
        {"shift_a", SHIFT_X}, {"shift_b", SHIFT_Z}, {"shift", SHIFT_ALL}
    };
    if (b->failed) return NULL;
    if (depth >= DP_MAX_DEPTH) return invalid(b, "Density graph too deep", NULL);
    if (cJSON_IsString(v)) return reference(b, string(v), depth);
    const char *type = string(field(v, "type"));
    if (b->dimension == DIM_END && vanilla(type, "end_islands"))
        return node(b, END_ISLANDS);
    if (b->dimension == DIM_END && vanilla(type, "end_outer_islands"))
        return node(b, OUTER_ISLANDS);
    if (cJSON_IsNumber(v) || vanilla(type, "constant") ||
        vanilla(type, "blend_alpha") || vanilla(type, "blend_offset")) {
        Expression *e = node(b, VALUE);
        if (!e) return NULL;
        if (vanilla(type, "blend_alpha")) e->low = 1;
        else if (!vanilla(type, "blend_offset") &&
            !dpNumber(cJSON_IsNumber(v) ? v : input(v, "value", "argument"), 1000000, &e->low))
            return invalid(b, "Invalid density constant", NULL);
        return e;
    }
    if (vanilla(type, "cache") || vanilla(type, "flat_cache") || vanilla(type, "cache_once") ||
        vanilla(type, "cache_2d") || vanilla(type, "cache_all_in_cell") ||
        vanilla(type, "interpolated"))
        return expression(b, input(v, "input", "argument"), depth+1);
    if (vanilla(type, "spline")) return spline(b, field(v, "spline"), depth+1);
    size_t i = 0;
    for (; i < sizeof(operations)/sizeof(*operations); i++)
        if (vanilla(type, operations[i].name)) break;
    if (i == sizeof(operations)/sizeof(*operations))
        return invalid(b, "Unsupported climate density function", type);
    Expression *e = node(b, operations[i].op);
    if (!e) return NULL;
    switch (e->op) {
    case ADD: case SUBTRACT: case MUL: case DIVIDE: case MINIMUM: case MAXIMUM:
        e->a = expression(b, input(v, "left", "argument1"), depth+1);
        e->b = expression(b, input(v, "right", "argument2"), depth+1);
        break;
    case INTERPOLATE:
        e->a = expression(b, field(v, "alpha"), depth+1);
        e->b = expression(b, field(v, "first"), depth+1);
        e->c = expression(b, field(v, "second"), depth+1);
        break;
    case INTERVAL:
        e->a = expression(b, field(v, "input"), depth+1);
        if (!e->a || !intervals(b, e, v, depth)) return NULL;
        break;
    case CLAMP:
        if (!number(v, "min", &e->low) || !number(v, "max", &e->high) || e->low > e->high)
            return invalid(b, "Invalid density clamp", NULL);
        e->a = expression(b, field(v, "input"), depth+1);
        break;
    case RANGE:
        if (!number(v, "min_inclusive", &e->low) || !number(v, "max_exclusive", &e->high))
            return invalid(b, "Invalid density range", NULL);
        e->a = expression(b, field(v, "input"), depth+1);
        e->b = expression(b, field(v, "when_in_range"), depth+1);
        e->c = expression(b, field(v, "when_out_of_range"), depth+1);
        break;
    case DISTANCE: {
        const cJSON *point = field(v, "point");
        if (!vanilla(string(field(v, "metric")), "euclidean") ||
            !cJSON_IsArray(point) || cJSON_GetArraySize(point) != 3)
            return invalid(b, "Expected a Euclidean distance to a point", NULL);
        for (int j = 0; j < 3; j++) {
            if (!dpInt(cJSON_GetArrayItem(point, j), -31000000, 31000000, e->data.point+j))
                return invalid(b, "Invalid distance coordinate", NULL);
        }
        break;
    }
    case SLICE: {
        const char *axis = string(field(v, "axis"));
        if ((!equal(axis, "x") && !equal(axis, "y") && !equal(axis, "z")) ||
            !dpInt(field(v, "coordinate"), -31000000, 31000000, &e->data.slice.at))
            return invalid(b, "Invalid density slice", axis);
        e->data.slice.axis = axis[0];
        e->b = expression(b, field(v, "input"), depth+1);
        break;
    }
    case GRADIENT: {
        const char *axis = vanilla(type, "gradient") ? string(field(v, "axis")) : "y";
        if (!equal(axis, "x") && !equal(axis, "y") && !equal(axis, "z"))
            return invalid(b, "Invalid gradient axis", axis);
        e->data.gradient.axis = axis[0];
        if (!dpNumber(input(v, "from_coordinate", "from_y"), 31000000, &e->low) ||
            !dpNumber(input(v, "to_coordinate", "to_y"), 31000000, &e->high) ||
            e->low >= e->high || !number(v, "from_value", &e->data.gradient.from) ||
            !number(v, "to_value", &e->data.gradient.to))
            return invalid(b, "Invalid density gradient", NULL);
        break;
    }
    case SAMPLE:
        if (!number(v, "xz_scale", &e->low) || !number(v, "y_scale", &e->high))
            return invalid(b, "Invalid noise scale", NULL);
        if (field(v, "shift_x")) e->a = expression(b, field(v, "shift_x"), depth+1);
        if (field(v, "shift_y")) e->b = expression(b, field(v, "shift_y"), depth+1);
        if (field(v, "shift_z")) e->c = expression(b, field(v, "shift_z"), depth+1);
        dpNoise(b, &e->data.sampler, string(field(v, "noise")));
        break;
    case SHIFT_X: case SHIFT_Z: case SHIFT_ALL:
        dpNoise(b, &e->data.sampler, string(input(v, "noise", "argument")));
        break;
    default:
        e->a = expression(b, input(v, "input", "argument"), depth+1);
    }
    return b->failed ? NULL : e;
}

// Packs can replace a terrain function without supplying noise settings.
// These roots influence the vanilla height projection but are not biome axes.
static int terrainOverride(const Builder *b)
{
    static const char *roots[] = {
        "factor", "jaggedness", "sloped_cheese", "final_density",
        "chunk_surface_level", "preliminary_surface_level"
    };
    const char *prefix = large(b) ? "overworld_large_biomes" : "overworld";
    for (size_t i = 0; i < sizeof(roots)/sizeof(*roots); i++) {
        char id[DP_ID];
        snprintf(id, sizeof(id), "%s/%s", prefix, roots[i]);
        if (dpGet(b, DP_REG_DENSITY, id)) return 1;
    }
    return dpGet(b, DP_REG_DENSITY, "overworld/base_3d_noise") ||
        dpGet(b, DP_REG_NOISE, "jagged");
}

static int overworldOverrides(const Builder *b, int *terrain)
{
    int custom = 0;
    if (terrainOverride(b)) *terrain = 1;
    for (int i = 0; i < STANDARD_COUNT; i++) {
        char name[DP_ID];
        pathOf(b, i, name);
        if (!dpGet(b, DP_REG_DENSITY, name)) continue;
        custom = 1;
        if (i >= CONTINENTS) *terrain = 1;
    }
    static const char *noises[] = {
        "temperature", "vegetation", "continentalness", "erosion", "offset", "ridge"
    };
    for (int i = 0; i < 6; i++) {
        char name[DP_ID];
        snprintf(name, sizeof(name), "%s%s", noises[i], i < 4 && large(b) ? "_large" : "");
        if (!dpGet(b, DP_REG_NOISE, name)) continue;
        custom = 1;
        if (i >= NP_CONTINENTALNESS) *terrain = 1;
    }
    return custom;
}

// A named expression normally runs once per sample. A slice has a separate
// position and cache, so a small graph of nested slices could require
// exponentially many evaluations. Bound the expanded work before sampling.
static int fits(const Expression *e, uint64_t *seen, int depth, int *budget)
{
    if (!e) return 1;
    if (depth >= DP_MAX_DEPTH || --*budget < 0) return 0;
    if (e->cache) {
        unsigned id = e->cache-1;
        uint64_t mask = UINT64_C(1) << (id & 63);
        if (seen[id >> 6] & mask) return 1;
        seen[id >> 6] |= mask;
    }
    depth++;
    if (e->op == SLICE) {
        uint64_t local[DP_MAX_REFS/64] = {0};
        return fits(e->b, local, depth, budget);
    }
    if (e->op == SPLINE) {
        for (int i = 0; i < e->data.spline.count; i++)
            if (!fits(e->data.spline.points[i].value, seen, depth, budget)) return 0;
    } else if (e->op == INTERVAL) {
        for (int i = 0; i <= e->data.intervals.count; i++)
            if (!fits(e->data.intervals.values[i], seen, depth, budget)) return 0;
    } else if (e->op == OFFSET && !fits(e->data.folded, seen, depth, budget)) {
        return 0;
    }
    return fits(e->a, seen, depth, budget) && fits(e->b, seen, depth, budget) &&
        fits(e->c, seen, depth, budget);
}

int dpClimate(Builder *b, int dim, const cJSON *settings)
{
    DataPack *dp = b->pack;
    BiomeSource *source = dp->source + dim+1;
    b->dimension = dim;
    const cJSON *router = field(settings, "noise_router");
    if (settings && !cJSON_IsObject(router))
        return dpFail(b, "Missing dimension noise router", NULL);
    int custom = router != NULL;
    int terrain = field(router, "final_density") || field(settings, "noise");
    if (dim == DIM_OVERWORLD) custom |= overworldOverrides(b, &terrain);
    if (dim == DIM_END && dpGet(b, DP_REG_DENSITY, "end/islands"))
        custom = terrain = 1;
    if (terrain) {
        dp->warnings |= DP_TERRAIN;
        dp->terrain |= 1u << (dim+1);
    }
    if (!custom || source->fixed != none) return 1;
    // Named functions are shared within a router. Their bindings (especially
    // shift and temperature) can differ between dimensions of the same world.
    for (int i = 0; i < b->count; i++) {
        Resource *r = b->resources+i;
        if (r->type == DP_REG_DENSITY || r->type == DP_REG_NOISE) r->compiled = NULL;
    }
    Climate *c = b->climate = source->climate = dpAlloc(b, 1, sizeof(*c));
    if (!c) return 0;
    const cJSON *legacy = field(settings, "legacy_random_source");
    c->legacy = cJSON_IsTrue(legacy) || (cJSON_IsNumber(legacy) && legacy->valueint);
    uint64_t seen[DP_MAX_REFS/64] = {0};
    int budget = DP_MAX_NODES * 2;
    for (int i = 0; i < 6; i++) {
        if (dim == DIM_END && !source->tree && i != EROSION) continue;
        const cJSON *root = field(router, paths[i]);
        if (root)
            c->roots[i] = expression(b, root, 0);
        else if (dim == DIM_OVERWORLD)
            c->roots[i] = standard(b, i, 0);
        else if (dim == DIM_END && i == EROSION)
            c->roots[i] = reference(b, "end/islands", 0);
        else
            continue; // Inherit vanilla axes omitted by a partial router.
        if (!c->roots[i]) return 0;
        if (!fits(c->roots[i], seen, 0, &budget))
            return dpFail(b, "Density graph exceeds the sampling limit", paths[i]);
    }
    return 1;
}
