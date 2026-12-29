#include "structures.h"
#include "../features/layout_internal.h"
#include "../util.h"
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

static int height(const cJSON *value, Height *y)
{
    if (dpInt(field(value, "absolute"), -4096, 4096, &y->value)) {
        y->kind = ABSOLUTE_Y;
    } else if (dpInt(field(value, "above_bottom"), 0, 4096, &y->value)) {
        y->kind = ABOVE_BOTTOM;
    } else if (dpInt(field(value, "below_top"), 0, 4096, &y->value)) {
        y->kind = BELOW_TOP;
    } else {
        return 0;
    }
    return 1;
}

static int resolveHeight(const BiomeSource *src, Height height)
{
    if (height.kind == ABOVE_BOTTOM) return src->bottom + height.value;
    if (height.kind == BELOW_TOP) return src->top - height.value;
    return height.value;
}

static int vector(const cJSON *v, int min, int max, Pos3 *pos)
{
    return cJSON_IsArray(v) && cJSON_GetArraySize(v) == 3 &&
        dpInt(v->child, min, max, &pos->x) &&
        dpInt(v->child->next, min, max, &pos->y) &&
        dpInt(v->child->next->next, min, max, &pos->z);
}

static int readTemplate(Builder *b, Root *root, const Resource *r, const char *anchor)
{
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
    return readTemplate(b, root, r, anchor);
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

// An NBT replacement can change a footprint without replacing the pool JSON.
// Retain the built-in fast path when every choice still uses vanilla metadata.
static int builtin(Builder *b, Start *s, int type, int variant, const char *anchor, int custom)
{
    LayoutRoot item;
    int mc = b->pack->mc;
    int count = type == Abandoned_Camp ? 10 : layoutStartRoot(mc, type, variant, 0, &item);
    if (!count) {
        if (custom) {
            s->estimated = 1;
            b->pack->warnings |= DP_START;
        }
        return 1;
    }
    const char *camp = type == Abandoned_Camp ? biome2str(mc, variant) : NULL;
    if (type == Abandoned_Camp && !camp) return dpFail(b, "Unknown camp biome", NULL);
    for (int i = 0; i < count; i++) {
        char id[DP_ID];
        if (camp) {
            snprintf(id, sizeof(id), "abandoned_camp/tent/%s/tent_%s_%d", camp, camp, i+1);
            item = (LayoutRoot){id, i == 2 || i == 7 ? 6 : 8, 8, {0}};
        } else {
            layoutStartRoot(mc, type, variant, i, &item);
        }
        Resource *r = dpGet(b, DP_REG_TEMPLATE, item.name);
        if (!s->roots) {
            if (!r && !custom) continue;
            s->roots = dpAlloc(b, count, sizeof(*s->roots));
            if (!s->roots) return 0;
            s->type = 0;
            s->count = s->total = count;
            // Restart to include the unchanged choices before the first replacement.
            if (i) { i = -1; continue; }
        }
        Root *root = s->roots + i;
        root->weight = 1;
        if (r) {
            if (!readTemplate(b, root, r, anchor)) return 0;
            s->estimated |= root->estimated;
        } else {
            root->x = item.x;
            root->z = item.z;
            if (anchor) root->anchor = item.anchor;
        }
    }
    return 1;
}

static int defaultStart(Builder *b, Start *s, int type, int variant)
{
    s->type = type;
    s->village = variant;
    s->project = type == Trail_Ruins || type == Village || type == Outpost || type == Abandoned_Camp;
    s->minY.value = type == Trail_Ruins ? -15 : type == Ancient_City ? -27 : type == Bastion ? 33 : 0;
    if (type == Trial_Chambers) {
        s->uniform = 1;
        s->minY.value = -40;
        s->maxY.value = -20;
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
        return 1;
    }
    const char *anchor = type == Ancient_City ? "minecraft:city_anchor" : NULL;
    if (!r) return builtin(b, s, type, variant, anchor, 0);
    s->type = 0;
    return pool(b, s, r, anchor);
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
            !height(field(v, "max_inclusive"), &s->maxY) ||
            (s->minY.kind == s->maxY.kind && (s->minY.kind == BELOW_TOP ?
                s->minY.value < s->maxY.value : s->minY.value > s->maxY.value)))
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
            return builtin(b, s, Abandoned_Camp, dpBiomeId(b->pack, id+strlen(prefix)), NULL, 1);
        }
    }
    for (size_t i = 0; i < sizeof(builtinPools)/sizeof(*builtinPools); i++) {
        if (!vanilla(name, builtinPools[i].pool)) continue;
        int t = builtinPools[i].type;
        if (anchor && (t != Ancient_City || !vanilla(anchor, "city_anchor"))) break;
        return builtin(b, s, t, builtinPools[i].village, anchor, 1);
    }
    b->pack->warnings |= DP_START;
    s->estimated = 1;
    return 1;
}

static int center(DataPack *dp, const Start *s, int x, int z, Pos3 *pos)
{
    uint64_t seed = dp->generator.seed;
    *pos = (Pos3){x+8, 64, z+8};
    const BiomeSource *src = &dp->source[dp->generator.dim+1];
    int project = s->project, y = resolveHeight(src, s->minY);
    if (jigsawType(s->type)) {
        StructureVariant variant = {.biome = s->village};
        // Only unmodified vanilla starts use this shortcut. Data-defined
        // starts below sample their own height before drawing the rotation.
        JigsawOptions options = {.flags = dp->flags};
        return getJigsawStart(pos, s->type, &variant, dp->mc, seed, x, z, &options);
    } else if (s->type == Fortress) {
        // NetherFortressStructure tests the chunk origin at Y 64.
        *pos = (Pos3){x, 64, z};
        return 1;
    } else if (s->type && s->type != Abandoned_Camp) {
        // Use the same sampling positions as isViableStructurePos.
        if (s->type == Mansion) *pos = (Pos3){x+7, src->top, z+7};
        else if (s->type == Monument) pos->y = 36;
        else if (dp->generator.dim == DIM_OVERWORLD) pos->y = src->top;
        return 1;
    } else {
        uint64_t rng = chunkGenerateRnd(seed, x >> 4, z >> 4);
        if (s->uniform) {
            int top = resolveHeight(src, s->maxY);
            if (top < y) return 0;
            y += nextInt(&rng, top - y + 1);
        }
        if (s->type == Abandoned_Camp) {
            *pos = campCenter(x, z, &rng);
        } else if (s->roots) {
            if (!s->count) return 0;
            int rot = nextInt(&rng, 4), draw = nextInt(&rng, s->total);
            const Root *r = s->roots;
            while (draw >= r->weight) draw -= (r++)->weight;
            if (r->empty) return 0;
            if (!r->estimated)
                *pos = footprintCenter(x, z, rot, r->x, r->z, r->anchor);
        }
    }
    if (project && dp->generator.dim == DIM_OVERWORLD) {
        JgSurface *surface = layoutSurface(dp->mc, dp->flags, seed);
        y += jigsawSurfaceY(surface, pos->x, pos->z);
    }
    pos->y = y;
    return 1;
}

int dpAccept(DataPack *dp, const Structure *s, int x, int z)
{
    int dim = dp->generator.dim;
    if (!(s->dims & (1u << (dim+1)))) return 0;
    const BiomeSource *src = &dp->source[dim+1];
    if (src->fixed != none && !s->start.roots) {
        if (!hasBiome(&s->biomes, src->fixed)) return 0;
        return s->start.type != Monument ||
            hasBiome(&dp->structures->monumentSurroundings, src->fixed);
    }
    Pos3 at;
    if (!center(dp, &s->start, x, z, &at)) return 0;
    int biome = getDataPackBiomeAt(dp, 4, at.x>>2, at.y>>2, at.z>>2);
    if (!hasBiome(&s->biomes, biome)) return 0;
    if (s->start.type == Monument) {
        // Match areBiomesViable at sea level minus the 29-block radius.
        for (int qz = (at.z-29)>>2; qz <= (at.z+29)>>2; qz++)
            for (int qx = (at.x-29)>>2; qx <= (at.x+29)>>2; qx++) {
                int neighbor = getDataPackBiomeAt(dp, 4, qx, (63-29)>>2, qz);
                if (!hasBiome(&dp->structures->monumentSurroundings, neighbor)) return 0;
            }
    }
    return 1;
}
