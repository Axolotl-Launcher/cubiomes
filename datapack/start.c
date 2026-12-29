#include "structures.h"
#include "../features/layout_internal.h"
#include "../util.h"
#include <limits.h>
#include <stdio.h>

static const struct {
    const char *pool;
    int type, village;
} builtinPools[] = {
    {"trail_ruins/tower", Trail_Ruins, 0},
    {"ancient_city/city_center", Ancient_City, 0},
    {"trial_chambers/chamber/end", Trial_Chambers, 0},
    {"pillager_outpost/base_plates", Outpost, 0},
    {"bastion/starts", Bastion, 0},
    {"village/plains/town_centers", Village, plains},
    {"village/desert/town_centers", Village, desert},
    {"village/savanna/town_centers", Village, savanna},
    {"village/taiga/town_centers", Village, taiga},
    {"village/snowy/town_centers", Village, snowy_plains},
};

static int height(const cJSON *value, int *y)
{
    int v;
    if (dpInt(field(value, "absolute"), -4096, 4096, y)) return 1;
    if (dpInt(field(value, "above_bottom"), 0, 4096, &v)) {
        *y = v - 64;
        return 1;
    }
    if (dpInt(field(value, "below_top"), 0, 4096, &v)) {
        *y = 319 - v;
        return 1;
    }
    return 0;
}

static int vector(const cJSON *v, int min, int max, Pos3 *pos)
{
    return cJSON_IsArray(v) && cJSON_GetArraySize(v) == 3 &&
        dpInt(v->child, min, max, &pos->x) &&
        dpInt(v->child->next, min, max, &pos->y) &&
        dpInt(v->child->next->next, min, max, &pos->z);
}

static int template(Builder *b, Root *root, const cJSON *v, const char *anchor)
{
    const char *type = string(field(v, "element_type"));
    if (vanilla(type, "empty_pool_element")) {
        root->empty = 1;
        return 1;
    }
    const char *name = string(field(v, "location"));
    Resource *r = dpGet(b, DP_REG_TEMPLATE, name);
    if (!r || !(vanilla(type, "single_pool_element") || vanilla(type, "legacy_single_pool_element"))) {
        root->estimated = 1;
        b->pack->warnings |= DP_START;
        return 1;
    }
    Pos3 size;
    if (!vector(cJSON_IsArray(r->json) ? r->json : field(r->json, "size"), 1, 512, &size))
        return dpFail(b, "Invalid template size", r->name);
    root->x = size.x;
    root->z = size.z;
    if (anchor) {
        const cJSON *anchors = field(r->json, "jigsaws");
        if (!anchors) {
            root->estimated = 1;
            b->pack->warnings |= DP_START;
        } else if (!field(anchors, anchor)) {
            root->empty = 1;
        } else if (!vector(field(anchors, anchor), 0, 511, &root->anchor)) {
            return dpFail(b, "Invalid jigsaw anchor", r->name);
        }
    }
    return 1;
}

static int pool(Builder *b, Start *s, const Resource *r, const char *anchor)
{
    const cJSON *elements = field(r->json, "elements"), *item;
    int n = cJSON_GetArraySize(elements);
    if (!cJSON_IsArray(elements) || n > 4096) return dpFail(b, "Invalid start pool", r->name);
    s->roots = dpAlloc(b, n ? n : 1, sizeof(*s->roots));
    if (!s->roots) return 0;
    cJSON_ArrayForEach(item, elements) {
        Root *root = s->roots+s->count++;
        if (!dpInt(field(item, "weight"), 1, 150, &root->weight))
            return dpFail(b, "Invalid pool weight", r->name);
        s->total += root->weight;
        if (!template(b, root, field(item, "element"), anchor)) return 0;
        s->estimated |= root->estimated;
    }
    return 1;
}

static int jigsawType(int type)
{
    return type == Village || type == Outpost || type == Ancient_City ||
        type == Trial_Chambers || type == Trail_Ruins || type == Bastion;
}

static int defaultStart(Builder *b, Start *s, int type, int variant)
{
    s->type = type;
    s->village = variant;
    s->project = type == Trail_Ruins || type == Village || type == Outpost || type == Abandoned_Camp;
    s->minY = type == Trail_Ruins ? -15 : type == Ancient_City ? -27 : type == Bastion ? 33 : 0;
    if (type == Trial_Chambers) {
        s->uniform = 1;
        s->minY = -40;
        s->maxY = -20;
    }
    // Overriding a vanilla pool does not require also replacing its structure.
    Resource *r = NULL;
    if (type == Abandoned_Camp) {
        char id[DP_ID];
        const char *name = biome2str(b->pack->mc, variant);
        if (!name) return dpFail(b, "Unknown abandoned camp variant", NULL);
        snprintf(id, sizeof(id), "abandoned_camp/tent/%s", name);
        r = dpGet(b, DP_REG_POOL, id);
    } else if (jigsawType(type)) {
        for (size_t i = 0; i < sizeof(builtinPools)/sizeof(*builtinPools); i++) {
            if (builtinPools[i].type == type && builtinPools[i].village == variant) {
                r = dpGet(b, DP_REG_POOL, builtinPools[i].pool);
                break;
            }
        }
    } else {
        s->estimated = 1;
    }
    if (!r) return 1;
    s->type = 0;
    return pool(b, s, r, type == Ancient_City ? "minecraft:city_anchor" : NULL);
}

int dpStart(Builder *b, Start *s, const cJSON *def, int type, int variant)
{
    if (!def) return defaultStart(b, s, type, variant);
    if (!typeIs(def, "jigsaw")) {
        if (type < 0) return dpFail(b, "Unsupported structure type", string(field(def, "type")));
        s->estimated = 1;
        return defaultStart(b, s, type, variant);
    }
    const cJSON *v = field(def, "start_height");
    if (typeIs(v, "constant")) v = field(v, "value");
    if (typeIs(v, "uniform")) {
        s->uniform = 1;
        if (field(v, "value")) v = field(v, "value");
        if (!height(field(v, "min_inclusive"), &s->minY) ||
            !height(field(v, "max_inclusive"), &s->maxY) || s->minY > s->maxY)
            return dpFail(b, "Invalid uniform start height", NULL);
    } else if (!height(v, &s->minY)) {
        return dpFail(b, "Unsupported start height", string(field(v, "type")));
    }
    const char *map = string(field(def, "project_start_to_heightmap"));
    if (map) {
        s->project = 1;
        if (!equal(map, "WORLD_SURFACE_WG")) {
            s->estimated = 1;
            b->pack->warnings |= DP_START;
        }
    }
    const char *anchor = string(field(def, "start_jigsaw_name"));
    const char *name = string(field(def, "start_pool"));
    Resource *r = dpGet(b, DP_REG_POOL, name);
    if (r) return pool(b, s, r, anchor);
    if (!name) return dpFail(b, "Missing start pool", NULL);
    if (b->pack->mc >= MC_26_3 && !anchor) {
        const char *id = !strncmp(name, "minecraft:", 10) ? name+10 : name;
        const char *prefix = "abandoned_camp/tent/";
        if (!strncmp(id, prefix, strlen(prefix)) && isViableFeatureBiome(b->pack->mc,
                Abandoned_Camp, dpBiomeId(b->pack, id+strlen(prefix)))) {
            s->type = Abandoned_Camp;
            return 1;
        }
    }
    for (size_t i = 0; i < sizeof(builtinPools)/sizeof(*builtinPools); i++) {
        if (!vanilla(name, builtinPools[i].pool)) continue;
        int t = builtinPools[i].type;
        // Reuse the versioned vanilla pool and rotation draw only when the
        // height provider consumes the same RNG calls before the pool draw.
        if ((t == Trial_Chambers) != s->uniform ||
            (t == Trial_Chambers && (s->minY != -40 || s->maxY != -20)) ||
            (t == Ancient_City ? !vanilla(anchor, "city_anchor") : anchor != NULL))
            break;
        s->type = t;
        s->village = builtinPools[i].village;
        return 1;
    }
    b->pack->warnings |= DP_START;
    s->estimated = 1;
    return 1;
}

static int surface(void *context, int x, int z)
{
    return dpHeight(context, x, z);
}

static void footprint(Pos3 *pos, int x, int z, int rot, int width, int depth, Pos3 anchor)
{
    Pos3 end = rotate(width-1, 0, depth-1, rot);
    Pos3 delta = rotate(anchor.x, 0, anchor.z, rot);
    pos->x = (2 * (x - delta.x) + end.x) / 2;
    pos->z = (2 * (z - delta.z) + end.z) / 2;
}

static int center(DataPack *dp, const Start *s, int x, int z, Pos3 *pos)
{
    uint64_t seed = dp->generator.seed;
    *pos = (Pos3){x+8, 64, z+8};
    int project = s->project, y = s->minY;
    if (jigsawType(s->type)) {
        StructureVariant variant = {.biome = s->village};
        JigsawOptions options = {.data = dp, .height = surface, .flags = dp->flags};
        if (!getJigsawStart(pos, s->type, &variant, dp->mc, seed, x, z, &options)) return 0;
        if (s->type == Trial_Chambers) return 1;
        if (s->type == Outpost || s->type == Trail_Ruins || s->type == Village) {
            if (s->type == Trail_Ruins) pos->y += 15;
            if (project) y += pos->y;
            project = 0;
        }
    } else if (s->type && s->type != Abandoned_Camp) {
        // Vanilla non-jigsaw structures use their standard surface slice.
        return 1;
    } else {
        uint64_t rng = chunkGenerateRnd(seed, x >> 4, z >> 4);
        if (s->uniform) y += nextInt(&rng, s->maxY - s->minY + 1);
        if (s->type == Abandoned_Camp) {
            // All 18 tent pools use the same footprints. Entries 3 and 8
            // are six blocks wide, the remaining eight are square.
            int rot = nextInt(&rng, 4), choice = nextInt(&rng, 10);
            int width = choice == 2 || choice == 7 ? 6 : 8;
            footprint(pos, x, z, rot, width, 8, (Pos3){0});
        } else if (s->roots) {
            if (!s->count) return 0;
            int rot = nextInt(&rng, 4), draw = nextInt(&rng, s->total);
            const Root *r = s->roots;
            while (draw >= r->weight) draw -= (r++)->weight;
            if (r->empty) return 0;
            if (!r->estimated)
                footprint(pos, x, z, rot, r->x, r->z, r->anchor);
        }
    }
    if (project && dp->generator.dim == DIM_OVERWORLD) {
        int height = dpHeight(dp, pos->x, pos->z);
        if (height == INT32_MIN) return 0;
        y += height;
    }
    pos->y = y;
    return 1;
}

int dpAccept(DataPack *dp, const Structure *s, int x, int z)
{
    int dim = dp->generator.dim;
    if (!(s->dims & (1u << (dim+1)))) return 0;
    const BiomeSource *src = &dp->source[dim+1];
    if (src->fixed != none && !s->start.roots)
        return hasBiome(&s->biomes, src->fixed);
    Pos3 at;
    if (!center(dp, &s->start, x, z, &at)) return 0;
    int biome = getDataPackBiomeAt(dp, 4, at.x>>2, at.y>>2, at.z>>2);
    return hasBiome(&s->biomes, biome);
}
