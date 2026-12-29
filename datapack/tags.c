#include "structures.h"
#include <stdio.h>

static const struct {
    const char *name;
    int ids[10];
} groups[] = {
    {"is_badlands", {badlands, eroded_badlands, wooded_badlands, none}},
    {"is_beach", {beach, snowy_beach, none}},
    {"is_cave", {lush_caves, deep_dark, dripstone_caves, sulfur_caves, ice_caves, none}},
    {"is_forest", {forest, flower_forest, birch_forest, old_growth_birch_forest,
        dappled_forest, dark_forest, pale_garden, grove, none}},
    {"is_hill", {windswept_hills, windswept_forest, windswept_gravelly_hills, none}},
    {"is_jungle", {bamboo_jungle, jungle, sparse_jungle, none}},
    {"is_mountain", {meadow, frozen_peaks, jagged_peaks, stony_peaks, snowy_slopes,
        cherry_grove, none}},
    {"is_river", {river, frozen_river, none}},
    {"is_savanna", {savanna, savanna_plateau, windswept_savanna, none}},
    {"is_taiga", {taiga, snowy_taiga, old_growth_pine_taiga, old_growth_spruce_taiga, none}},
    {"has_structure/ocean_ruin_cold", {frozen_ocean, cold_ocean, ocean, deep_frozen_ocean,
        deep_cold_ocean, deep_ocean, none}},
    {"has_structure/ocean_ruin_warm", {lukewarm_ocean, warm_ocean, deep_lukewarm_ocean, none}},
    {"has_structure/ruined_portal_swamp", {swamp, mangrove_swamp, none}},
    {"has_structure/ruined_portal_desert", {desert, none}},
    {"has_structure/village_plains", {plains, meadow, none}},
    {"has_structure/village_desert", {desert, none}},
    {"has_structure/village_savanna", {savanna, none}},
    {"has_structure/village_taiga", {taiga, none}},
    {"has_structure/village_snowy", {snowy_plains, none}},
    {"has_structure/bastion_remnant", {crimson_forest, nether_wastes, soul_sand_valley,
        warped_forest, none}},
    {"has_structure/nether_fossil", {soul_sand_valley, none}},
    {"has_structure/end_city", {end_highlands, end_midlands, none}},
};

static int resolve(Builder *b, const char *name, int required, int depth, BiomeSet *out);

static int base(Builder *b, const char *name, int depth, BiomeSet *out)
{
    if (!name) return 0;
    if (!strncmp(name, "minecraft:", 10)) name += 10;
    if (strchr(name, ':')) return 0;
    int mc = b->pack->mc;
    for (size_t i = 0; i < sizeof(groups)/sizeof(*groups); i++) {
        if (!equal(name, groups[i].name)) continue;
        for (int j = 0; groups[i].ids[j] != none; j++) {
            int id = groups[i].ids[j];
            if (biomeExists(mc, id)) insertBiome(out, id);
        }
        return 1;
    }
    static const struct { const char *name, *tag; } links[] = {
        {"buried_treasure", "is_beach"}, {"shipwreck_beached", "is_beach"},
        {"shipwreck", "is_ocean"}, {"stronghold", "is_overworld"},
        {"mineshaft_mesa", "is_badlands"}, {"ocean_monument", "is_deep_ocean"},
        {"ruined_portal_nether", "is_nether"}, {"ruined_portal_ocean", "is_ocean"},
        {"ruined_portal_jungle", "is_jungle"}, {"nether_fortress", "is_nether"}
    };
    int type = -1;
    if (!strncmp(name, "has_structure/", 14)) {
        const char *id = name+14;
        for (size_t i = 0; i < sizeof(links)/sizeof(*links); i++)
            if (equal(links[i].name, id)) return resolve(b, links[i].tag, 1, depth+1, out);
        if (!strncmp(id, "abandoned_camp_", 15)) {
            insertBiome(out, dpBiomeId(b->pack, id+15));
            return 1;
        }
        int village;
        type = dpStructureType(id, &village);
        if (type < 0) return 0;
    }
    int oceanTag = equal(name, "is_ocean");
    int deepTag = equal(name, "is_deep_ocean");
    int strongholdTag = equal(name, "stronghold_biased_to");
    int dim = equal(name, "is_overworld") ? DIM_OVERWORLD :
        equal(name, "is_nether") ? DIM_NETHER : equal(name, "is_end") ? DIM_END : 2;
    if (type < 0 && !oceanTag && !deepTag && !strongholdTag && dim == 2) return 0;
    if (oceanTag && !resolve(b, "is_deep_ocean", 1, depth+1, out)) return 0;
    for (int i = 0; i < 256; i++) {
        if (!biomeExists(mc, i)) continue;
        int match = dim != 2 ? (dim == DIM_OVERWORLD ? isOverworld(mc, i) : getDimension(i) == dim) :
            oceanTag ? isShallowOcean(i) : deepTag ? isDeepOcean(i) :
            strongholdTag ? isStrongholdBiome(mc, i) : isViableFeatureBiome(mc, type, i);
        if (type == Mineshaft && isMesa(i)) match = 0;
        if (match) insertBiome(out, i);
    }
    return 1;
}

static int member(Builder *b, const cJSON *value, int depth, BiomeSet *out)
{
    int required = !cJSON_IsFalse(field(value, "required"));
    const char *name = string(cJSON_IsObject(value) ? field(value, "id") : value);
    if (!name || !name[0] || strlen(name) >= DP_ID)
        return dpFail(b, "Invalid biome tag member", name);
    if (name[0] == '#') return resolve(b, name+1, required, depth+1, out);
    int id = dpBiomeId(b->pack, name);
    if (id == none && required) b->pack->warnings |= DP_BIOME_TAG;
    insertBiome(out, id);
    return 1;
}

static int resolve(Builder *b, const char *name, int required, int depth, BiomeSet *out)
{
    if (depth >= DP_MAX_DEPTH) return dpFail(b, "Biome tag nesting too deep", name);
    Resource *r = dpGet(b, DP_REG_BIOME_TAG, name);
    if (!r) {
        if (!base(b, name, depth, out) && required) b->pack->warnings |= DP_BIOME_TAG;
        return !b->failed;
    }
    if (r->busy) return dpFail(b, "Circular biome tag", name);
    BiomeSet *set = r->compiled;
    if (!set) {
        r->busy = 1;
        set = dpAlloc(b, 1, sizeof(*set));
        if (!set) return 0;
        const Resource *first = r;
        while (!cJSON_IsTrue(field(first->json, "replace")) && first != b->resources &&
               first[-1].type == DP_REG_BIOME_TAG && equal(first[-1].name, r->name)) first--;
        if (!cJSON_IsTrue(field(first->json, "replace"))) base(b, r->name, depth, set);
        for (const Resource *v = first; v <= r; v++) {
            const cJSON *list = field(v->json, "values"), *item;
            if (!cJSON_IsArray(list)) return dpFail(b, "Invalid biome tag", name);
            cJSON_ArrayForEach(item, list)
                if (!member(b, item, depth, set)) return 0;
        }
        r->compiled = set;
        r->busy = 0;
    }
    for (int i = 0; i < 4; i++) out->bits[i] |= set->bits[i];
    return !b->failed;
}

int dpResolveTag(Builder *b, const char *name, BiomeSet *out)
{
    return resolve(b, name, 1, 0, out);
}

int dpTag(Builder *b, const cJSON *biomes, BiomeSet *out)
{
    if (cJSON_IsArray(biomes)) {
        const cJSON *v;
        cJSON_ArrayForEach(v, biomes)
            if (!member(b, v, 0, out)) return 0;
        return 1;
    }
    return member(b, biomes, 0, out);
}
