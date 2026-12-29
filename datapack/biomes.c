#include "internal.h"
#include "../util.h"

#include <limits.h>
#include <stdlib.h>

typedef struct {
    int lo[6], hi[6];
    int offset;
} Box;

typedef struct {
    Box box;
    int order, id, key;
} Point;

struct ClimateTree {
    Box bounds;
    ClimateTree *left, *right;
    Point *points;
    int count;
};

const char *getDataPackBiomeName(const DataPack *dp, int id, uint32_t *color)
{
    if (!dp || (unsigned)id >= 256 || !dp->biomes[id]) return NULL;
    if (color) *color = dp->color[id];
    return dp->biomes[id];
}

unsigned getDataPackBiomeDims(const DataPack *dp, int id)
{
    if (!dp) return 0;
    unsigned mask = 0;
    for (int d = 0; d < 3; d++)
        if (hasBiome(&dp->source[d].possible, id)) mask |= 1u << d;
    return mask;
}

static int builtin(int mc, const char *name)
{
    for (int i = 0; i < 256; i++)
        if (biomeExists(mc, i) && vanilla(name, biome2str(mc, i))) return i;
    return none;
}

int dpBiomeId(const DataPack *dp, const char *name)
{
    if (!name) return none;
    for (int i = 0; i < 256; i++) {
        const char *id = dp->biomes[i];
        if (id && (equal(id, name) || (!strncmp(id, "minecraft:", 10) && vanilla(name, id+10))))
            return i;
    }
    return builtin(dp->mc, name);
}

static int parseColor(const cJSON *value, uint32_t *rgb)
{
    const char *s = string(value);
    if (s && s[0] == '#' && strlen(s) == 7 && strspn(s+1, "0123456789abcdefABCDEF") == 6) {
        *rgb = strtoul(s+1, NULL, 16);
        return 1;
    }
    int color;
    if (!dpInt(value, 0, 0xffffff, &color)) return 0;
    *rgb = color;
    return 1;
}

// Community map colors are keyed by full biome ID. A higher priority pack
// can recolor one entry without discarding colors for unrelated biomes.
static int mapColor(const Builder *b, const char *name, uint32_t *rgb)
{
    const Resource *r = dpGet(b, DP_REG_COLORS, "c:biome_colors");
    while (r && r->type == DP_REG_COLORS) {
        const cJSON *entry = field(r->json, name);
        int red, green, blue;
        if (dpInt(field(entry, "r"), 0, 255, &red) &&
            dpInt(field(entry, "g"), 0, 255, &green) &&
            dpInt(field(entry, "b"), 0, 255, &blue)) {
            *rgb = (uint32_t)(red << 16 | green << 8 | blue);
            return 1;
        }
        if (r == b->resources) break;
        r--;
    }
    return 0;
}

static int palette(Builder *b)
{
    DataPack *dp = b->pack;
    int slot = 255;
    for (int i = 0; i < b->count; i++) {
        const Resource *r = b->resources+i;
        if (r->type != DP_REG_BIOME || !dpLast(b, i)) continue;
        if (!cJSON_IsObject(r->json)) return dpFail(b, "Invalid biome", r->name);
        int id = builtin(dp->mc, r->name);
        const cJSON *effects = field(r->json, "effects");
        uint32_t color;
        if (!mapColor(b, r->name, &color) &&
            !parseColor(field(effects, "grass_color"), &color) &&
            !parseColor(field(effects, "foliage_color"), &color)) {
            if (id != none) continue;
            // Many packs give every biome the same water color. Give each
            // namespace:path a stable swatch instead of a sea of blue.
            uint32_t h = 2166136261u;
            for (const char *s = r->name; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
            color = ((h ^ (h >> 9)) & 0xbfbfbf) + 0x303030;
        }
        if (id == none) {
            while (slot >= 0 && (biomeExists(dp->mc, slot) || biomeExists(MC_NEWEST, slot)))
                slot--;
            if (slot < 0) return dpFail(b, "Biome palette exhausted", r->name);
            id = slot--;
        }
        dp->biomes[id] = r->name;
        dp->color[id] = color;
    }
    return 1;
}

static int comparePoint(const void *a, const void *b)
{
    const Point *p = a, *q = b;
    return p->key != q->key ? p->key - q->key : p->order - q->order;
}

// Split where the point centers vary most. A node's enclosing box and
// smallest offset give a lower bound even for overlapping climate ranges.
static ClimateTree *build(Builder *b, Point *p, int n)
{
    ClimateTree *t = dpAlloc(b, 1, sizeof(*t));
    if (!t) return NULL;
    t->bounds = p->box;
    int axis = 0, span = -1;
    for (int k = 0; k < 6; k++) {
        int min = INT_MAX, max = INT_MIN;
        for (int i = 0; i < n; i++) {
            const Box *box = &p[i].box;
            int lo = box->lo[k], hi = box->hi[k];
            if (lo < t->bounds.lo[k]) t->bounds.lo[k] = lo;
            if (hi > t->bounds.hi[k]) t->bounds.hi[k] = hi;
            if (lo+hi < min) min = lo+hi;
            if (lo+hi > max) max = lo+hi;
            if (box->offset < t->bounds.offset) t->bounds.offset = box->offset;
        }
        if (max - min > span) {
            axis = k;
            span = max - min;
        }
    }
    if (n <= 6) {
        t->points = p;
        t->count = n;
    } else {
        for (int i = 0; i < n; i++)
            p[i].key = p[i].box.lo[axis] + p[i].box.hi[axis];
        qsort(p, n, sizeof(*p), comparePoint);
        t->left = build(b, p, n/2);
        if (!t->left) return NULL;
        t->right = build(b, p + n/2, n - n/2);
        if (!t->right) return NULL;
    }
    return t;
}

static int quantize(const cJSON *v, int *out)
{
    double d;
    if (!dpNumber(v, 2.0, &d)) return 0;
    *out = (int)((float)d * 10000.0f);
    return 1;
}

static int parameters(const cJSON *params, Box *box)
{
    static const char *axes[] = {
        "temperature", "humidity", "continentalness", "erosion", "depth", "weirdness"
    };
    for (int k = 0; k < 6; k++) {
        const cJSON *q = field(params, axes[k]);
        if (cJSON_IsArray(q)) {
            if (cJSON_GetArraySize(q) != 2 ||
                !quantize(q->child, &box->lo[k]) || !quantize(q->child->next, &box->hi[k]) ||
                box->lo[k] > box->hi[k]) return 0;
        } else {
            if (!quantize(q, &box->lo[k])) return 0;
            box->hi[k] = box->lo[k];
        }
    }
    return quantize(field(params, "offset"), &box->offset) &&
        box->offset >= 0 && box->offset <= 10000;
}

static int distribution(Builder *b, BiomeSource *src, const cJSON *list)
{
    int n = cJSON_GetArraySize(list);
    if (!cJSON_IsArray(list) || n < 1 || n > 32768)
        return dpFail(b, "Invalid multi_noise biome list", NULL);
    Point *points = dpAlloc(b, n, sizeof(*points));
    if (!points) return 0;
    const cJSON *entry;
    int i = 0;
    cJSON_ArrayForEach(entry, list) {
        const char *name = string(field(entry, "biome"));
        int id = dpBiomeId(b->pack, name);
        if (id == none) return dpFail(b, "Unknown biome in multi_noise", name);
        if (!parameters(field(entry, "parameters"), &points[i].box))
            return dpFail(b, "Invalid climate parameters", name);
        points[i].id = id;
        points[i].order = i;
        insertBiome(&src->possible, id);
        i++;
    }
    src->tree = build(b, points, n);
    return src->tree != NULL;
}

static int biomeSource(Builder *b, int dim, const cJSON *source)
{
    DataPack *dp = b->pack;
    BiomeSource *src = &dp->source[dim+1];
    src->fixed = none;
    if (typeIs(source, "fixed")) {
        const char *name = string(field(source, "biome"));
        src->fixed = dpBiomeId(dp, name);
        if (src->fixed == none) return dpFail(b, "Unknown fixed biome", name);
        insertBiome(&src->possible, src->fixed);
        return 1;
    }
    if (dim == DIM_END && !typeIs(source, "multi_noise")) {
        if (source && !typeIs(source, "the_end"))
            return dpFail(b, "Unsupported biome source", string(field(source, "type")));
    } else {
        if (source && !typeIs(source, "multi_noise"))
            return dpFail(b, "Unsupported biome source", string(field(source, "type")));
        // A pack can replace the named parameters without replacing any
        // dimension or world preset that refers to those parameters.
        const char *fallback = dim == DIM_OVERWORLD ? "overworld" : "nether";
        const char *preset = source ? string(field(source, "preset")) : fallback;
        const cJSON *entries = field(source, "biomes");
        if (preset) {
            const Resource *params = dpGet(b, DP_REG_PARAMETERS, preset);
            if (params) {
                entries = field(params->json, "biomes");
                if (!entries) entries = field(params->json, "lithostitched:biomes");
                if (!entries) preset = string(field(params->json, "preset"));
            }
        }
        if (entries) return distribution(b, src, entries);
        if (dim == DIM_END || !vanilla(preset, fallback))
            return dpFail(b, "Unsupported multi_noise preset", preset);
    }
    for (int id = 0; id < 256; id++)
        if (biomeExists(dp->mc, id) && getDimension(id) == dim)
            insertBiome(&src->possible, id);
    return 1;
}

static const cJSON *dimension(const cJSON *root, const char *id)
{
    const cJSON *value = field(root, id);
    return value ? value : field(root, id + 10);
}

// The named Nether preset can still be used with a replacement noise
// router. Its other four coordinates are zero for every point.
static int netherPreset(Builder *b, BiomeSource *src)
{
    static const int values[5][4] = {
        {nether_wastes, 0, 0, 0}, {soul_sand_valley, 0, -5000, 0},
        {crimson_forest, 4000, 0, 0}, {warped_forest, 0, 5000, 3750},
        {basalt_deltas, -5000, 0, 1750}
    };
    Point *points = dpAlloc(b, 5, sizeof(*points));
    if (!points) return 0;
    for (int i = 0; i < 5; i++) {
        points[i].order = i;
        points[i].id = values[i][0];
        points[i].box.lo[0] = points[i].box.hi[0] = values[i][1];
        points[i].box.lo[1] = points[i].box.hi[1] = values[i][2];
        points[i].box.offset = values[i][3];
    }
    src->tree = build(b, points, 5);
    return src->tree != NULL;
}

static int router(Builder *b, int dim, const cJSON *settings)
{
    const char *fallback = dim == DIM_NETHER ? "nether" : dim == DIM_END ? "end" :
        (b->pack->flags & LARGE_BIOMES) ? "large_biomes" : "overworld";
    const char *name = settings ? string(settings) : fallback;
    if (name) {
        const Resource *s = dpGet(b, DP_REG_SETTINGS, name);
        if (!s && !vanilla(name, fallback))
            return dpFail(b, "Unsupported noise settings", name);
        settings = s ? s->json : NULL;
    }
    BiomeSource *src = b->pack->source + dim+1;
    src->bottom = dim == DIM_OVERWORLD ? -64 : 0;
    int height = dim == DIM_OVERWORLD ? 384 : 128;
    const cJSON *noise = field(settings, "noise");
    if ((field(noise, "min_y") && !dpInt(field(noise, "min_y"), -4096, 4096, &src->bottom)) ||
        (field(noise, "height") && !dpInt(field(noise, "height"), 1, 8192, &height)))
        return dpFail(b, "Invalid noise bounds", name);
    src->top = src->bottom + height - 1;
    if (!dpClimate(b, dim, settings)) return 0;
    if (dim == DIM_NETHER && src->climate && !src->tree) return netherPreset(b, src);
    return 1;
}

int dpBiomes(Builder *b, const cJSON *snapshot)
{
    static const char *ids[] = {"minecraft:the_nether", "minecraft:overworld", "minecraft:the_end"};
    DataPack *dp = b->pack;
    if (!palette(b)) return 0;
    const char *preset = string(field(snapshot, "preset"));
    int large = !!(dp->flags & LARGE_BIOMES);
    const char *defaultPreset = large ? "large_biomes" : "normal";
    const Resource *world = dpGet(b, DP_REG_PRESET, preset ? preset : defaultPreset);
    if (preset && !world && !vanilla(preset, defaultPreset))
        return dpFail(b, "Unknown world preset", preset);
    const cJSON *dimensions = world ? field(world->json, "dimensions") : NULL;
    if (world && !cJSON_IsObject(dimensions)) return dpFail(b, "Missing dimensions", world->name);
    const cJSON *saved = field(snapshot, "dimensions");
    const cJSON *sources[] = {dimensions, saved};
    for (int i = 0; i < 2; i++) {
        if (sources[i] && !cJSON_IsObject(sources[i])) return dpFail(b, "Invalid dimensions", NULL);
        const cJSON *d;
        cJSON_ArrayForEach(d, sources[i])
            if (!vanilla(d->string, "the_nether") && !vanilla(d->string, "overworld") &&
                !vanilla(d->string, "the_end")) dp->warnings |= DP_DIMENSION;
    }
    for (int i = 0; i < b->count; i++) {
        const Resource *r = b->resources+i;
        if (r->type == DP_REG_DIMENSION && !equal(r->name, ids[0]) && !equal(r->name, ids[1]) &&
            !equal(r->name, ids[2])) dp->warnings |= DP_DIMENSION;
    }
    for (int dim = -1; dim <= 1; dim++) {
        const char *id = ids[dim+1];
        const Resource *r = dpGet(b, DP_REG_DIMENSION, id);
        const cJSON *def = dimension(saved, id);
        if (!def) def = r ? r->json : dimension(dimensions, id);
        const cJSON *gen = field(def, "generator");
        const cJSON *source = field(gen, "biome_source");
        if (def && (!typeIs(gen, "noise") || !source))
            return dpFail(b, "Unsupported dimension generator", id);
        if (!biomeSource(b, dim, source)) return 0;
        if (!router(b, dim, field(gen, "settings"))) return 0;
    }
    for (int i = 0; i < 256; i++)
        if (dp->biomes[i] && !getDataPackBiomeDims(dp, i))
            dp->warnings |= DP_INACTIVE;
    return 1;
}

int hasDataPackBiomeSource(const DataPack *dp, int dim)
{
    if (!dp || dim < -1 || dim > 1) return 0;
    const BiomeSource *s = dp->source + dim + 1;
    return s->fixed != none || s->tree || s->climate;
}

typedef struct {
    const int64_t *np;
    int64_t distance;
    int exclusive, order, id;
} Search;

static int64_t distanceTo(const Search *s, const Box *box)
{
    int64_t sum = (int64_t)box->offset * box->offset;
    for (int k = 0; k < 6; k++) {
        int64_t a = s->np[k] - box->hi[k] + s->exclusive;
        int64_t b = box->lo[k] - s->np[k];
        int64_t d = a > 0 ? a : b > 0 ? b : 0;
        sum += d*d;
    }
    return sum;
}

static void nearest(const ClimateTree *t, Search *s)
{
    if (t->count) {
        for (int i = 0; i < t->count; i++) {
            const Point *p = t->points + i;
            int64_t d = distanceTo(s, &p->box);
            if (d < s->distance || (d == s->distance && p->order < s->order)) {
                s->distance = d;
                s->order = p->order;
                s->id = p->id;
            }
        }
        return;
    }
    int64_t a = distanceTo(s, &t->left->bounds), b = distanceTo(s, &t->right->bounds);
    if (a <= b) {
        if (a <= s->distance) nearest(t->left, s);
        if (b <= s->distance) nearest(t->right, s);
    } else {
        if (b <= s->distance) nearest(t->right, s);
        if (a <= s->distance) nearest(t->left, s);
    }
}

int getDataPackBiomeAt(const DataPack *dp, int scale, int x, int y, int z)
{
    if (!dp || !dp->ready || !dpBounds(x, z) || y < -32768 || y > 32767 ||
        (scale != 1 && scale != 4)) return none;
    if (scale == 4 && (x < -8000000 || x > 8000000 || z < -8000000 || z > 8000000))
        return none;
    const Generator *g = &dp->generator;
    const BiomeSource *s = dp->source + g->dim + 1;
    if (s->fixed != none) return s->fixed;
    if (scale == 1) voronoiAccess3D(g->sha, x, y, z, &x, &y, &z);
    int64_t np[6] = {0};
    if (g->dim == DIM_OVERWORLD && !s->climate)
        sampleBiomeNoise(&g->bn, np, x, y, z, NULL, SAMPLE_NO_BIOME);
    else if (g->dim == DIM_END && !s->tree && s->climate)
        return dpEndBiome(dp, x, y, z);
    else if (s->tree || s->climate)
        dpSampleClimate(dp, np, x, y, z);
    else
        return getBiomeAt(g, 4, x, y, z);
    if (!s->tree) return climateToBiome(dp->mc, (const uint64_t *)np, NULL);
    Search search = {np, INT64_MAX, dp->mc >= MC_26_4, INT_MAX, none};
    nearest(s->tree, &search);
    return search.id;
}
