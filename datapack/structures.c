#include "structures.h"
#include <limits.h>
#include <stdio.h>

static const struct {
    int type;
    const char *name, *tag;
    int variant;
} vanillaTypes[] = {
    {Desert_Pyramid, "desert_pyramid", NULL, 0},
    {Jungle_Pyramid, "jungle_pyramid", "jungle_temple", 0},
    {Swamp_Hut, "swamp_hut", NULL, 0},
    {Igloo, "igloo", NULL, 0},
    {Village, "village_plains", NULL, plains},
    {Village, "village_desert", NULL, desert},
    {Village, "village_taiga", NULL, taiga},
    {Village, "village_snowy", NULL, snowy_plains},
    {Village, "village_savanna", NULL, savanna},
    {Ocean_Ruin, "ocean_ruin_cold", NULL, 0},
    {Ocean_Ruin, "ocean_ruin_warm", NULL, 0},
    {Shipwreck, "shipwreck", NULL, 0},
    {Shipwreck, "shipwreck_beached", NULL, 0},
    {Monument, "monument", "ocean_monument", 0},
    {Mansion, "mansion", "woodland_mansion", 0},
    {Outpost, "pillager_outpost", NULL, 0},
    {Ruined_Portal, "ruined_portal", "ruined_portal_standard", 0},
    {Ruined_Portal, "ruined_portal_desert", NULL, 0},
    {Ruined_Portal, "ruined_portal_jungle", NULL, 0},
    {Ruined_Portal, "ruined_portal_mountain", NULL, 0},
    {Ruined_Portal, "ruined_portal_swamp", NULL, 0},
    {Ruined_Portal, "ruined_portal_ocean", NULL, 0},
    {Ruined_Portal_N, "ruined_portal_nether", NULL, 0},
    {Ancient_City, "ancient_city", NULL, 0},
    {Treasure, "buried_treasure", NULL, 0},
    {Mineshaft, "mineshaft", NULL, 0},
    {Mineshaft, "mineshaft_mesa", NULL, 0},
    {Fortress, "fortress", "nether_fortress", 0},
    {Bastion, "bastion_remnant", NULL, 0},
    {Nether_Fossil, "nether_fossil", NULL, 0},
    {End_City, "end_city", NULL, 0},
    {Trail_Ruins, "trail_ruins", NULL, 0},
    {Trial_Chambers, "trial_chambers", NULL, 0},
    {Stronghold, "stronghold", NULL, 0},
#define CAMP(id) {Abandoned_Camp, "abandoned_camp_" #id, NULL, id}
    CAMP(bamboo_jungle), CAMP(birch_forest), CAMP(cherry_grove), CAMP(dappled_forest),
    CAMP(flower_forest), CAMP(forest), CAMP(meadow), CAMP(old_growth_birch_forest),
    CAMP(old_growth_pine_taiga), CAMP(old_growth_spruce_taiga), CAMP(pale_garden),
    CAMP(savanna), CAMP(snowy_taiga), CAMP(sparse_jungle), CAMP(swamp), CAMP(taiga),
    CAMP(windswept_forest), CAMP(wooded_badlands)
#undef CAMP
};
#define N_TYPES (sizeof(vanillaTypes) / sizeof(*vanillaTypes))

const char *dpSetName(int type)
{
    static const char *names[FEATURE_NUM] = {
        [Desert_Pyramid] = "desert_pyramids", [Jungle_Pyramid] = "jungle_temples",
        [Swamp_Hut] = "swamp_huts", [Igloo] = "igloos", [Village] = "villages",
        [Ocean_Ruin] = "ocean_ruins", [Shipwreck] = "shipwrecks", [Monument] = "ocean_monuments",
        [Mansion] = "woodland_mansions", [Outpost] = "pillager_outposts",
        [Ruined_Portal] = "ruined_portals", [Ruined_Portal_N] = "ruined_portals",
        [Ancient_City] = "ancient_cities", [Treasure] = "buried_treasures",
        [Mineshaft] = "mineshafts", [Fortress] = "nether_complexes", [Bastion] = "nether_complexes",
        [Nether_Fossil] = "nether_fossils", [End_City] = "end_cities",
        [Trail_Ruins] = "trail_ruins", [Trial_Chambers] = "trial_chambers",
        [Stronghold] = "strongholds", [Abandoned_Camp] = "abandoned_camp"
    };
    return (unsigned)type < FEATURE_NUM ? names[type] : NULL;
}

int dpStructureType(const char *name, int *village)
{
    for (size_t i = 0; i < N_TYPES; i++) {
        if (vanilla(name, vanillaTypes[i].name) || vanilla(name, vanillaTypes[i].tag)) {
            *village = vanillaTypes[i].variant;
            return vanillaTypes[i].type;
        }
    }
    return -1;
}

static unsigned dimensions(const DataPack *dp, const BiomeSet *mask)
{
    unsigned dims = 0;
    for (int d = 0; d < 3; d++) {
        for (int i = 0; i < 4; i++)
            if (mask->bits[i] & dp->source[d].possible.bits[i]) dims |= 1u << d;
    }
    return dims;
}

static int definition(Builder *b, Structure *s, const Resource *r)
{
    s->id = r->name;
    if (!dpTag(b, field(r->json, "biomes"), &s->biomes)) return 0;
    s->dims = dimensions(b->pack, &s->biomes);
    int village = 0;
    const char *type = string(field(r->json, "type"));
    int t = dpStructureType(type, &village);
    if (vanilla(type, "ocean_ruin")) t = Ocean_Ruin;
    if (t > 0) b->pack->warnings |= DP_START;
    if (!dpStart(b, &s->start, r->json, t, village)) return 0;
    if (s->start.project && (s->dims & ~2u)) {
        s->start.estimated = 1;
        b->pack->warnings |= DP_START;
    }
    return 1;
}

// Runtime codecs can reject a selected structure or consume arbitrary RNG.
// Suppress the whole affected set instead of biasing its remaining weights.
static int runtimeType(const cJSON *v)
{
    const char *type = string(field(v, "type"));
    return type && strchr(type, ':') && strncmp(type, "minecraft:", 10);
}

static int requiresCode(const Resource *r)
{
    return r && (runtimeType(r->json) || runtimeType(field(r->json, "start_height")));
}

static int vanillaRules(Builder *b)
{
    DataPack *dp = b->pack;
    Structures *ss = dp->structures;
    ss->vanilla = dpAlloc(b, N_TYPES, sizeof(Structure));
    ss->strongholds = dpAlloc(b, 1, sizeof(Placement));
    if (!ss->vanilla || !ss->strongholds || !dpVanillaRings(b, ss->strongholds)) return 0;
    for (int i = 1; i < FEATURE_NUM; i++)
        ss->replaced[i] = dpGet(b, DP_REG_STRUCTURE_SET, dpSetName(i)) != NULL;
    for (size_t i = 0; i < N_TYPES; i++) {
        Structure *s = ss->vanilla+i;
        int type = vanillaTypes[i].type;
        const char *name = vanillaTypes[i].name;
        const Resource *r = dpGet(b, DP_REG_STRUCTURE, name);
        if (requiresCode(r)) {
            ss->replaced[type] = 1;
            dp->warnings |= DP_PLACEMENT;
            continue;
        }
        if (r) {
            ss->modified[type] = 1;
            if (!definition(b, s, r)) return 0;
            continue;
        }
        if (type == Abandoned_Camp && dp->mc < MC_26_3) continue;
        char id[DP_ID], tag[DP_ID];
        snprintf(id, sizeof(id), "minecraft:%s", name);
        char *copy = dpAlloc(b, strlen(id)+1, 1);
        if (!copy) return 0;
        s->id = strcpy(copy, id);
        snprintf(tag, sizeof(tag), "has_structure/%s", vanillaTypes[i].tag ? vanillaTypes[i].tag : name);
        if (!dpResolveTag(b, tag, &s->biomes, &ss->modified[type])) return 0;
        s->dims = dimensions(dp, &s->biomes);
        if (!dpStart(b, &s->start, NULL, type, vanillaTypes[i].variant)) return 0;
        if (s->start.roots) ss->modified[type] = 1;
    }
    if (!dpResolveTag(b, "required_ocean_monument_surrounding",
                      &ss->monumentSurroundings, &ss->modified[Monument])) return 0;
    if (ss->replaced[Village]) ss->modified[Outpost] = 1;
    // A change to either member affects the whole nether_complexes draw.
    if (ss->replaced[Fortress] || ss->replaced[Bastion])
        ss->replaced[Fortress] = ss->replaced[Bastion] = 1;
    if (ss->modified[Fortress] || ss->modified[Bastion])
        ss->modified[Fortress] = ss->modified[Bastion] = 1;
    StructureConfig config;
    if (getStructureConfig(Village, dp->mc, &config)) {
        ss->villages.vanilla = Village;
        ss->villages.spacing = config.regionSize;
        ss->villages.frequency = 1;
    }
    return 1;
}

static int structure(Builder *b, const char *name, int *index)
{
    Structures *ss = b->pack->structures;
    if (!name) return dpFail(b, "Missing structure ID", NULL);
    const Resource *r = dpGet(b, DP_REG_STRUCTURE, name);
    for (int i = 0; i < ss->count; i++) {
        if (equal(ss->types[i].id, r ? r->name : name) ||
            (!r && !strncmp(ss->types[i].id, "minecraft:", 10) &&
             vanilla(name, ss->types[i].id+10))) {
            *index = i;
            return 1;
        }
    }
    if (ss->count >= DP_MAX_STRUCTURES) return dpFail(b, "Too many structures", name);
    *index = ss->count++;
    Structure *s = ss->types + *index;
    if (r) return definition(b, s, r);
    for (size_t i = 0; i < N_TYPES; i++) {
        if (vanilla(name, vanillaTypes[i].name) && ss->vanilla[i].id) {
            *s = ss->vanilla[i];
            if (s->start.estimated) b->pack->warnings |= DP_START;
            return 1;
        }
    }
    return dpFail(b, "Unknown structure", name);
}

static int structureSet(Builder *b, Resource *r, StructureSet *set)
{
    if (r->compiled) {
        set->placement = *(Placement *)r->compiled;
    } else {
        r->busy = 1;
        if (!dpPlacement(b, &set->placement, field(r->json, "placement"), 0)) return 0;
        r->busy = 0;
        r->compiled = &set->placement;
    }
    if (vanilla(r->name, "villages")) b->pack->structures->villages = set->placement;
    if (!set->placement.frequency) return 1;
    const cJSON *entries = field(r->json, "structures"), *v;
    int n = cJSON_GetArraySize(entries);
    if (!cJSON_IsArray(entries) || n > DP_SET_SIZE)
        return dpFail(b, "Invalid structure set", r->name);
    if (!n) return 1;
    cJSON_ArrayForEach(v, entries) {
        const char *id = string(field(v, "structure"));
        if (requiresCode(dpGet(b, DP_REG_STRUCTURE, id))) {
            b->pack->warnings |= DP_PLACEMENT;
            return 1;
        }
    }
    set->choices = dpAlloc(b, n, sizeof(*set->choices));
    if (!set->choices) return 0;
    cJSON_ArrayForEach(v, entries) {
        Choice *c = set->choices + set->count++;
        if (!dpInt(field(v, "weight"), 1, INT_MAX - set->weight, &c->weight))
            return dpFail(b, "Invalid structure weight", r->name);
        set->weight += c->weight;
        if (!structure(b, string(field(v, "structure")), &c->index)) return 0;
        set->dims |= b->pack->structures->types[c->index].dims;
    }
    return 1;
}

int dpStructures(Builder *b)
{
    Structures *ss = b->pack->structures = dpAlloc(b, 1, sizeof(*ss));
    if (!ss || !vanillaRules(b)) return 0;
    int sets = 0;
    for (int i = 0; i < b->count; i++)
        if (b->resources[i].type == DP_REG_STRUCTURE_SET && dpLast(b, i)) sets++;
    if (!sets) return 1;
    if (b->pack->mc < MC_1_19_2)
        return dpFail(b, "Data-driven structures require Java 1.19+", NULL);
    if (sets > DP_MAX_SETS) return dpFail(b, "Too many structure sets", NULL);
    ss->sets = dpAlloc(b, sets, sizeof(*ss->sets));
    ss->types = dpAlloc(b, DP_MAX_STRUCTURES, sizeof(*ss->types));
    if (!ss->sets || !ss->types) return 0;
    for (int i = 0; i < b->count; i++) {
        Resource *r = b->resources+i;
        if (r->type != DP_REG_STRUCTURE_SET || !dpLast(b, i)) continue;
        if (!structureSet(b, r, ss->sets + ss->setCount++)) return 0;
    }
    return 1;
}

int getDataPackStructureCount(const DataPack *dp)
{
    return dp ? dp->structures->count : 0;
}

const char *getDataPackStructureName(const DataPack *dp, int index)
{
    if (index < 0 || index >= getDataPackStructureCount(dp)) return NULL;
    return dp->structures->types[index].id;
}

unsigned getDataPackStructureDims(const DataPack *dp, int index)
{
    if (index < 0 || index >= getDataPackStructureCount(dp)) return 0;
    return dp->structures->types[index].dims;
}

int isDataPackStructureEstimated(const DataPack *dp, int index)
{
    if (index < 0 || index >= getDataPackStructureCount(dp)) return 0;
    const Structure *s = dp->structures->types + index;
    return s->start.estimated || (s->start.project && (s->dims & dp->terrain));
}

static int selectStart(DataPack *dp, const StructureSet *set, Pos at)
{
    const Structure *types = dp->structures->types;
    const Choice *choices = set->choices;
    if (set->count == 1)
        return dpAccept(dp, types + choices[0].index, at.x, at.z) ? choices[0].index : -1;
    uint64_t rng = chunkGenerateRnd(dp->generator.seed, at.x >> 4, at.z >> 4);
    int weight = set->weight;
    unsigned char used[DP_SET_SIZE] = {0};
    // Retry unsuccessful candidates without replacement, preserving list
    // order. Each structure's start draws from a separate chunk stream.
    while (weight > 0) {
        int draw = nextInt(&rng, weight);
        for (int i = 0; i < set->count; i++) {
            if (used[i]) continue;
            draw -= choices[i].weight;
            if (draw >= 0) continue;
            int index = choices[i].index;
            if (dpAccept(dp, types + index, at.x, at.z)) return index;
            weight -= choices[i].weight;
            used[i] = 1;
            break;
        }
    }
    return -1;
}

int getDataPackStarts(DataPack *dp, int x0, int z0, int x1, int z1,
        int structure, DataPackStart *out, int capacity)
{
    if (!dp || !dp->ready || !dpBounds(x0, z0) || !dpBounds(x1, z1) ||
        x0 > x1 || z0 > z1 || capacity < 0 || (capacity && !out) ||
        structure < -1 || structure >= getDataPackStructureCount(dp)) return -1;
    Structures *ss = dp->structures;
    ss->budget = 4194304;
    int n = 0;
    for (int k = 0; k < ss->setCount; k++) {
        StructureSet *set = ss->sets + k;
        if (!(set->dims & (1u << (dp->generator.dim+1)))) continue;
        if (structure >= 0) {
            int i = 0;
            for (; i < set->count; i++)
                if (set->choices[i].index == structure) break;
            if (i == set->count) continue;
        }
        Placement *p = &set->placement;
        int span = p->spacing * 16;
        int rx0 = p->count ? 0 : floordiv(x0, span);
        int rx1 = p->count ? p->count-1 : floordiv(x1, span);
        int rz0 = p->count ? 0 : floordiv(z0, span);
        int rz1 = p->count ? 0 : floordiv(z1, span);
        if ((int64_t)(rx1-rx0+1)*(rz1-rz0+1) > ss->budget) return -1;
        for (int rz = rz0; rz <= rz1; rz++) {
            for (int rx = rx0; rx <= rx1; rx++) {
                Pos at;
                if (ss->budget < 0) return -1;
                if (p->count && !dpRingNear(dp, p, rx, x0, z0, x1, z1)) continue;
                if (!dpCandidate(dp, p, rx, rz, &at) ||
                    at.x < x0 || at.x > x1 || at.z < z0 || at.z > z1) continue;
                int index = selectStart(dp, set, at);
                if (index < 0 || (structure >= 0 && structure != index)) continue;
                if (n < capacity) out[n] = (DataPackStart){at.x, at.z, index};
                n++;
            }
        }
    }
    return ss->budget < 0 ? -1 : n;
}

static int activeType(const DataPack *dp, int type)
{
    return dp && dp->ready && type > 0 && type < FEATURE_NUM && !dp->structures->replaced[type];
}

int getDataPackStructurePos(const DataPack *dp, int type, int rx, int rz, Pos *out)
{
    if (!activeType(dp, type) || !out) return 0;
    const Generator *g = &dp->generator;
    // getStructurePos(Bastion) normally discards a fortress-first draw.
    // A changed fortress biome filter can make a bastion win on the retry.
    if (type == Bastion && (dp->structures->modified[type] || hasDataPackBiomeSource(dp, g->dim)))
        type = Fortress;
    return getStructurePos(type, dp->mc, g->seed, rx, rz, out);
}

int isViableDataPackFeatureBiome(const DataPack *dp, int type, int biome)
{
    if (!activeType(dp, type) || (unsigned)biome >= 256) return 0;
    int known = 0;
    for (size_t i = 0; i < N_TYPES; i++) {
        if (vanillaTypes[i].type != type) continue;
        known = 1;
        if (hasBiome(&dp->structures->vanilla[i].biomes, biome)) return 1;
    }
    return !known && biomeExists(dp->mc, biome) && isViableFeatureBiome(dp->mc, type, biome);
}

static int variantAt(DataPack *dp, int type, int x, int z)
{
    int result = -1;
    for (size_t i = 0; i < N_TYPES; i++) {
        if (vanillaTypes[i].type != type) continue;
        result = 0;
        if (dpAccept(dp, &dp->structures->vanilla[i], x & ~15, z & ~15)) return 1;
    }
    return result;
}

int isViableDataPackStructurePos(DataPack *dp, int type, int x, int z)
{
    if (!activeType(dp, type) || !dpBounds(x, z)) return 0;
    Structures *ss = dp->structures;
    Generator *g = &dp->generator;
    if (!ss->modified[type] && !hasDataPackBiomeSource(dp, g->dim))
        return isViableStructurePos(type, g, x, z, 0);
    if (type == Fortress || type == Bastion) {
        uint64_t rng = chunkGenerateRnd(g->seed, x >> 4, z >> 4);
        int first = nextInt(&rng, 5) < 2 ? Fortress : Bastion;
        if (type != first && variantAt(dp, first, x, z) > 0) return 0;
    }
    if (type == Outpost) {
        ss->budget = 65536;
        if (dpNearby(dp, &ss->villages, x>>4, z>>4, 10)) return 0;
    }
    int accepted = variantAt(dp, type, x, z);
    if (accepted >= 0) return accepted;
    if (type == Desert_Well) {
        int biome = getDataPackBiomeAt(dp, 4, x>>2, 16, z>>2);
        return biomeExists(dp->mc, biome) && isViableFeatureBiome(dp->mc, type, biome);
    }
    return isViableStructurePos(type, g, x, z, 0);
}
