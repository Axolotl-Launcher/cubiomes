#include "internal.h"
#include "../features/layout_internal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

// Profile allocations share a lifetime. Keeping them together also makes a
// failure half way through a nested tag or density graph cheap to unwind.
struct Memory {
    Memory *next;
    size_t free;
    union { uint64_t integer; double number; void *ptr; } data[];
};

int dpFail(Builder *b, const char *reason, const char *id)
{
    if (!b->failed && b->errorSize)
        snprintf(b->error, b->errorSize, "%s%s%.255s", reason, id ? ": " : "", id ? id : "");
    b->failed = 1;
    return 0;
}

void *dpAlloc(Builder *b, size_t count, size_t size)
{
    const size_t limit = 64 * 1024 * 1024;
    Memory *m = b->pack->memory;
    size_t unit = sizeof(*m->data);
    if (!size || !count || count > limit / size)
        goto fail;
    size_t need = (count * size + unit - 1) / unit;
    if (!m || m->free < need) {
        size_t units = need < 1024 ? 1024 : need;
        size_t bytes = sizeof(*m) + units * unit;
        if (bytes > limit - b->allocated)
            goto fail;
        m = calloc(1, bytes);
        if (!m) goto fail;
        b->allocated += bytes;
        m->next = b->pack->memory;
        m->free = units;
        b->pack->memory = m;
    }
    m->free -= need;
    return &m->data[m->free];
fail:
    dpFail(b, "Data pack allocation limit exceeded", NULL);
    return NULL;
}

int dpNumber(const cJSON *value, double limit, double *out)
{
    if (!cJSON_IsNumber(value) || !isfinite(value->valuedouble) ||
        fabs(value->valuedouble) > limit)
        return 0;
    *out = value->valuedouble;
    return 1;
}

int dpInt(const cJSON *value, int min, int max, int *out)
{
    if (!cJSON_IsNumber(value) || value->valuedouble != value->valueint ||
        value->valueint < min || value->valueint > max)
        return 0;
    *out = value->valueint;
    return 1;
}

static int compare(const void *a, const void *b)
{
    const Resource *x = a, *y = b;
    if (x->type != y->type) return (int)x->type - (int)y->type;
    int c = strcmp(x->name, y->name);
    return c ? c : x->order - y->order;
}

// Upper bound, so the last pack wins. Biome tags walk backwards from here
// to the first replace=true entry, then apply additions in pack order.
Resource *dpGet(const Builder *b, Registry type, const char *id)
{
    if (!id || strlen(id) >= DP_ID) return NULL;
    char name[DP_ID];
    if (!strchr(id, ':')) {
        if (snprintf(name, sizeof(name), "minecraft:%s", id) >= DP_ID) return NULL;
        id = name;
    }
    Resource key = {type, b->count, id, NULL, NULL, 0};
    int lo = 0, hi = b->count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (compare(b->resources + mid, &key) <= 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (!lo) return NULL;
    Resource *r = &b->resources[lo-1];
    return r->type == type && equal(r->name, id) ? r : NULL;
}

int dpLast(const Builder *b, int i)
{
    const Resource *r = &b->resources[i];
    return i+1 == b->count || r[1].type != r->type || !equal(r[1].name, r->name);
}

static int pathPart(const char *start, const char *end, int slash)
{
    if (end <= start || *start == '/' || end[-1] == '/') return 0;
    for (const char *p = start; p < end; p++) {
        if (*p >= 'a' && *p <= 'z') continue;
        if (*p >= '0' && *p <= '9') continue;
        if (*p == '-' || *p == '_') continue;
        if (*p == '.' && (p == start || p[-1] == '/') &&
            (p+1 == end || p[1] == '/' || (p[1] == '.' && (p+2 == end || p[2] == '/'))))
            return 0;
        if (*p == '.' || (slash && *p == '/' && p[1] != '/')) continue;
        return 0;
    }
    return 1;
}

static int resource(Builder *b, const cJSON *entry)
{
    static const char *dirs[DP_REG_NREGISTRIES] = {
        "worldgen/biome/", "tags/worldgen/biome/", "worldgen/world_preset/",
        "dimension/", "worldgen/multi_noise_biome_source_parameter_list/",
        "worldgen/noise_settings/", "worldgen/density_function/", "worldgen/noise/",
        "worldgen/structure/", "worldgen/structure_set/", "worldgen/template_pool/",
        "structure/", "worldgen/"
    };
    const char *path = entry->string;
    if (!path || strncmp(path, "data/", 5)) return 1;
    const char *ns = path + 5, *dir = strchr(ns, '/');
    if (!dir) return 1;
    dir++;
    int type;
    const char *key = NULL;
    for (type = 0; type < DP_REG_NREGISTRIES; type++) {
        const char *prefix = dirs[type];
        if (type == DP_REG_TEMPLATE && b->pack->mc < MC_1_21_1) prefix = "structures/";
        size_t len = strlen(prefix);
        if (!strncmp(dir, prefix, len)) {
            key = dir + len;
            break;
        }
    }
    if (!key) return 1;
    if (type == DP_REG_COLORS && !equal(path, "data/c/worldgen/biome_colors.json"))
        return 1;
    const char *ext = strrchr(key, '.');
    if (!equal(ext, type == DP_REG_TEMPLATE ? ".nbt" : ".json")) return 1;
    size_t nsLen = dir - ns - 1, keyLen = ext - key, len = nsLen + 1 + keyLen;
    if (len >= DP_ID || !pathPart(ns, dir-1, 0) || !pathPart(key, ext, 1))
        return dpFail(b, "Invalid resource path", path);
    char *id = dpAlloc(b, len+1, 1);
    if (!id) return 0;
    memcpy(id, ns, nsLen);
    id[nsLen] = ':';
    memcpy(id + nsLen+1, key, keyLen);
    int i = b->count++;
    b->resources[i] = (Resource){type, i, id, entry, NULL, 0};
    return 1;
}

static int resources(Builder *b, const cJSON *snapshot)
{
    const cJSON *packs = field(snapshot, "packs"), *pack, *entry;
    if (!cJSON_IsArray(packs) || cJSON_GetArraySize(packs) > 256)
        return dpFail(b, "Expected an ordered array of packs", NULL);
    int n = 0;
    cJSON_ArrayForEach(pack, packs) {
        if (!cJSON_IsObject(pack)) return dpFail(b, "Expected a resource dictionary", NULL);
        cJSON_ArrayForEach(entry, pack)
            if (++n > DP_MAX_RESOURCES) return dpFail(b, "Too many resources", NULL);
    }
    b->resources = calloc(n ? n : 1, sizeof(Resource));
    if (!b->resources) return dpFail(b, "Could not allocate resource index", NULL);
    cJSON_ArrayForEach(pack, packs) {
        cJSON_ArrayForEach(entry, pack)
            if (!resource(b, entry)) return 0;
    }
    qsort(b->resources, b->count, sizeof(Resource), compare);
    return 1;
}

DataPack *compileDataPack(int mc, uint32_t flags, const cJSON *snapshot,
        char *error, size_t errorSize)
{
    Builder b = {.error = error, .errorSize = error ? errorSize : 0};
    if (b.errorSize) *error = 0;
    DataPack *dp = b.pack = calloc(1, sizeof(DataPack));
    if (!dp) {
        dpFail(&b, "Could not allocate data pack", NULL);
        return NULL;
    }
    dp->mc = mc;
    dp->flags = flags;
    if (mc < MC_1_18 || mc > MC_NEWEST)
        dpFail(&b, "Worldgen data packs require a supported Java 1.18+ version", NULL);
    else if (!resources(&b, snapshot) || !dpBiomes(&b, snapshot) || !dpStructures(&b))
        dpFail(&b, "Invalid worldgen data pack", NULL);
    free(b.resources);
    if (b.failed) {
        freeDataPack(dp);
        return NULL;
    }
    setupGenerator(&dp->generator, mc, flags);
    return dp;
}

DataPack *loadDataPack(int mc, uint32_t flags, const char *json,
        char *error, size_t errorSize)
{
    const char *message = "Invalid data pack JSON";
    // Bound nesting before entering the recursive cJSON parser.
    int quoted = 0, depth = 0;
    if (!json || strlen(json) > 16 * 1024 * 1024) goto invalid;
    for (const char *p = json; *p; p++) {
        if (quoted && *p == '\\' && p[1]) p++;
        else if (*p == '"') quoted = !quoted;
        else if (!quoted && (*p == '[' || *p == '{')) {
            if (++depth > 128) goto invalid;
        } else if (!quoted && (*p == ']' || *p == '}')) {
            if (--depth < 0) goto invalid;
        }
    }
    cJSON *snapshot = cJSON_ParseWithOpts(json, NULL, 1);
    if (!snapshot) goto invalid;
    DataPack *dp = compileDataPack(mc, flags, snapshot, error, errorSize);
    cJSON_Delete(snapshot);
    return dp;
invalid:
    if (error && errorSize) snprintf(error, errorSize, "%s", message);
    return NULL;
}

void freeDataPack(DataPack *dp)
{
    if (!dp) return;
    while (dp->memory) {
        Memory *next = dp->memory->next;
        free(dp->memory);
        dp->memory = next;
    }
    free(dp->surface);
    free(dp);
}

unsigned getDataPackWarnings(const DataPack *dp)
{
    return dp ? dp->warnings : 0;
}

int applyDataPackSeed(DataPack *dp, int dim, uint64_t seed)
{
    if (!dp || dim < -1 || dim > 1) return 0;
    if (dp->ready && dp->generator.dim == dim && dp->generator.seed == seed) return 1;
    free(dp->surface);
    dp->surface = NULL;
    applySeed(&dp->generator, dim, seed);
    if (dp->source[dim+1].climate) dpSeedClimate(dp, seed);
    dp->ready = 1;
    return 1;
}

int dpBounds(int x, int z)
{
    return x >= -31000000 && x <= 31000000 && z >= -31000000 && z <= 31000000;
}

int dpHeight(DataPack *dp, int x, int z)
{
    if (!dp->surface)
        dp->surface = newLayoutSurface(dp->mc, dp->flags, dp->generator.seed);
    return dp->surface ? jigsawSurfaceY(dp->surface, x, z) : INT32_MIN;
}
