#include "testing.h"
#include "../datapack.h"
#include "../finders.h"
#include "../features/jigsaw.h"

#define FIXED "\"data/minecraft/dimension/overworld.json\":{\"generator\":{" \
    "\"type\":\"noise\",\"biome_source\":{\"type\":\"fixed\",\"biome\":\"plains\"}}}"
#define ENTRY(ID,BIOME) "\"data/p/worldgen/structure/" ID ".json\":{\"type\":\"jigsaw\"," \
    "\"biomes\":\"" BIOME "\",\"start_pool\":\"p:root\",\"start_height\":{\"absolute\":20}}"
#define POOL "\"data/p/worldgen/template_pool/root.json\":{\"elements\":[{\"weight\":1," \
    "\"element\":{\"element_type\":\"single_pool_element\",\"location\":\"p:house\"}}]}," \
    "\"data/p/structure/house.nbt\":[5,4,9]"
#define SPREAD "\"type\":\"random_spread\",\"salt\":934,\"spacing\":8,\"separation\":4," \
    "\"spread_type\":\"triangular\""
#define CHOICES "\"structures\":[{\"structure\":\"p:one\",\"weight\":1}," \
    "{\"structure\":\"p:two\",\"weight\":2}]"
#define SELECT(ID,P) "\"data/p/worldgen/structure_set/" ID ".json\":{\"placement\":{" P "}," CHOICES "}"
#define TESTPACK(BIOME,SET) "{\"packs\":[{" FIXED "," ENTRY("one","plains") "," \
    ENTRY("two",BIOME) "," POOL "," SET "}]}"
#define EXCLUDE(ID) ",\"exclusion_zone\":{\"other_set\":\"p:" ID "\",\"chunk_count\":1}"

static DataPack *profile(const char *json, int expected)
{
    char error[320];
    DataPack *dp = loadDataPack(MC_26_4, 0, json, error, sizeof(error));
    if (!dp && expected) fprintf(stderr, "Unexpected load failure: %s\n", error);
    if (dp) applyDataPackSeed(dp, DIM_OVERWORLD, 12345);
    return dp;
}

static int test_weighted(int reduce, int fallback)
{
    const char *both = TESTPACK("plains", SELECT("set", SPREAD));
    const char *half = TESTPACK("plains", SELECT("set", SPREAD ",\"frequency\":0.5"));
    const char *retry = TESTPACK("desert", SELECT("set", SPREAD));
    DataPack *dp = profile(reduce ? half : fallback ? retry : both, 1);
    if (!dp) return 1;
    int ret = 0;
    // Independent java.util.Random reference. The offset draw bound is a
    // power of two, where a modulo shortcut changes most chunk positions.
    static const int expected[][4] = {
        {-240,-256,1,1},{-96,-224,1,0},{0,-224,1,0},{144,-224,1,1},
        {-208,-80,0,0},{-112,-128,1,0},{32,-96,1,0},{144,-112,1,0},
        {-240,32,1,1},{-128,16,0,0},{0,16,1,1},{144,16,1,1},
        {-208,128,0,0},{-128,160,0,1},{16,160,0,1},{144,160,1,1},
    };
    DataPackStart starts[16];
    int n = getDataPackStarts(dp, -256, -256, 255, 255, -1, starts, 16);
    int count = 0, first = 0;
    for (int i = 0; i < 16; i++) {
        if (reduce && !expected[i][3]) continue;
        int index = fallback ? 0 : expected[i][2];
        if (count < n) {
            ASSERT_EQ(ret, starts[count].x, expected[i][0]);
            ASSERT_EQ(ret, starts[count].z, expected[i][1]);
            ASSERT_EQ(ret, starts[count].structure, index);
        }
        first += !index;
        count++;
    }
    ASSERT_EQ(ret, n, count);
    // Filtering must happen after the weighted draw and biome retries.
    ASSERT_EQ(ret, getDataPackStarts(dp, -256, -256, 255, 255, 0, NULL, 0), first);
    ASSERT_EQ(ret, getDataPackStarts(dp, -256, -256, 255, 255, 1, starts, 1), count-first);
    ASSERT_EQ(ret, getDataPackStarts(dp, -30000000, -30000000, 30000000, 30000000,
        -1, NULL, 0), -1);
    freeDataPack(dp);
    return ret;
}

static int test_exclusion(void)
{
    DataPack *dp = profile(TESTPACK("plains",
        SELECT("a", SPREAD EXCLUDE("b")) ","
        "\"data/p/worldgen/structure_set/b.json\":{\"placement\":{" SPREAD "},"
        "\"structures\":[{\"structure\":\"p:neither\",\"weight\":1}]}," ENTRY("neither","desert")), 1);
    if (!dp) return 1;
    int ret = 0;
    // An excluded potential placement does not need to pass the biome test.
    ASSERT_EQ(ret, getDataPackStarts(dp, -256, -256, 255, 255, -1, NULL, 0), 0);
    freeDataPack(dp);
    dp = profile(TESTPACK("plains", SELECT("a", SPREAD EXCLUDE("b")) ","
        SELECT("b", SPREAD EXCLUDE("a"))), 0);
    ASSERT_TRUE(ret, dp == NULL);
    freeDataPack(dp);
    dp = profile(TESTPACK("plains", SELECT("a", "\"type\":\"random_spread\","
        "\"salt\":1,\"spacing\":8,\"separation\":8")), 0);
    ASSERT_TRUE(ret, dp == NULL);
    freeDataPack(dp);
    return ret;
}

static int test_rings(void)
{
    const char *json = TESTPACK("plains", SELECT("ring", "\"type\":\"concentric_rings\","
        "\"salt\":0,\"distance\":32,\"spread\":3,\"count\":5,\"preferred_biomes\":\"desert\""));
    DataPack *dp = profile(json, 1);
    if (!dp) return 1;
    int ret = 0;
    for (int seed = -1; seed <= 1; seed++) {
        StrongholdIter sh;
        initFirstStronghold(&sh, MC_26_4, seed);
        ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, seed));
        DataPackStart starts[5];
        int n = getDataPackStarts(dp, -8192, -8192, 8191, 8191, -1, starts, 5);
        ASSERT_EQ(ret, n, 5);
        for (int i = 0; i < n && i < 5; i++) {
            // The first ring has the same three positions for any count >= 3.
            nextStronghold(&sh, NULL);
            if (i < 3) {
                ASSERT_EQ(ret, starts[i].x, sh.pos.x-4);
                ASSERT_EQ(ret, starts[i].z, sh.pos.z-4);
            }
        }
    }
    freeDataPack(dp);
    return ret;
}

static int check_ring_windows(int mc)
{
    char error[240];
    DataPack *dp = loadDataPack(mc, 0, "{\"packs\":[{" FIXED "}]}", error, sizeof(error));
    if (!dp) return 1;
    int ret = 0;
    Pos all[128], hit;
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 12345));
    for (int i = 0; i < 128; i++)
        ASSERT_TRUE(ret, getDataPackStronghold(dp, i, &all[i].x, &all[i].z));

    // Generate a different seed between the full and out-of-order point
    // queries. Even the final ring can be requested first after a reseed.
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 1));
    ASSERT_EQ(ret, getDataPackStrongholds(dp, -30000, -30000, 30000, 30000, &hit, 1), 128);
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 12345));
    ASSERT_EQ(ret, getDataPackStrongholds(dp, -512, -512, 511, 511, NULL, 0), 0);
    // Resume a partially resolved ring prefix several times. In 1.19.2
    // missing a single biome-search RNG draw moves later rings.
    for (int r = 1600; r <= 12800; r *= 2) {
        Pos subset[128];
        int n = getDataPackStrongholds(dp, -r, -r, r, r, subset, 128);
        int k = 0;
        for (int i = 0; i < 128; i++) {
            Pos p = all[i];
            if (p.x < -r || p.x > r || p.z < -r || p.z > r) continue;
            if (k < n) {
                ASSERT_EQ(ret, subset[k].x, p.x);
                ASSERT_EQ(ret, subset[k].z, p.z);
            }
            k++;
        }
        ASSERT_EQ(ret, n, k);
    }
    for (int i = 127; i >= 0; i--) {
        Pos p = all[i];
        int n = getDataPackStrongholds(dp, p.x, p.z, p.x, p.z, &hit, 1);
        ASSERT_EQ(ret, n, 1);
        if (n) {
            ASSERT_EQ(ret, hit.x, p.x);
            ASSERT_EQ(ret, hit.z, p.z);
        }
        ASSERT_EQ(ret, getDataPackStrongholds(dp, p.x-1, p.z, p.x-1, p.z, NULL, 0), 0);
    }
    ASSERT_EQ(ret, getDataPackStrongholds(dp, -30000, -30000, 30000, 30000, NULL, 0), 128);
    ASSERT_EQ(ret, getDataPackStrongholds(dp, 0, 0, -1, 1, NULL, 0), -1);
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_NETHER, 12345));
    ASSERT_EQ(ret, getDataPackStrongholds(dp, -30000, -30000, 30000, 30000, NULL, 0), 0);
    freeDataPack(dp);
    return ret;
}

static int test_vanilla_tags(void)
{
    const char *json = "{\"packs\":[{" FIXED ","
        "\"data/minecraft/tags/worldgen/biome/has_structure/trail_ruins.json\":"
        "{\"values\":[\"plains\"]},"
        "\"data/minecraft/worldgen/structure_set/villages.json\":"
        "{\"placement\":{" SPREAD "},\"structures\":[]}}]}";
    DataPack *dp = profile(json, 1);
    if (!dp) return 1;
    int ret = 0;
    ASSERT_TRUE(ret, isViableDataPackStructurePos(dp, Trail_Ruins, 1328, 336));
    ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Village, 16, 16), 0);
    freeDataPack(dp);
    return ret;
}

static int test_inherited_tags(void)
{
    int ret = 0;
    // Neither the structure nor its direct tag was changed. Make the nested
    // tags the only reason the vanilla shortcut is inapplicable.
    DataPack *dp = profile("{\"packs\":[{"
        "\"data/minecraft/tags/worldgen/biome/is_beach.json\":{\"replace\":true,\"values\":[]},"
        "\"data/minecraft/tags/worldgen/biome/is_deep_ocean.json\":{\"replace\":true,\"values\":[]},"
        "\"data/minecraft/tags/worldgen/biome/is_ocean.json\":{\"replace\":true,\"values\":[]}}]}", 1);
    if (!dp) return 1;
    ASSERT_TRUE(ret, !hasDataPackBiomeSource(dp, DIM_OVERWORLD));
    int beaches = 0, seas = 0;
    Generator g;
    setupGenerator(&g, MC_26_4, 0);
    applySeed(&g, DIM_OVERWORLD, 12345);
    for (int i = -64; i < 64; i++) {
        int x = 64*i, z = -96*i;
        beaches += !!isViableStructurePos(Treasure, &g, x, z, 0);
        seas += !!isViableStructurePos(Shipwreck, &g, x, z, 0);
        ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Treasure, x, z), 0);
        ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Shipwreck, x, z), 0);
    }
    ASSERT_TRUE(ret, beaches && seas);
    freeDataPack(dp);
    dp = profile("{\"packs\":[{" FIXED ","
        "\"data/minecraft/tags/worldgen/biome/is_deep_ocean.json\":{\"values\":[\"plains\"]},"
        "\"data/minecraft/tags/worldgen/biome/is_overworld.json\":{\"replace\":true,\"values\":[]}}]}", 1);
    if (!dp) return 1;
    int x, z;
    ASSERT_TRUE(ret, isViableDataPackStructurePos(dp, Shipwreck, 0, 0));
    ASSERT_TRUE(ret, isViableDataPackStructurePos(dp, Monument, 0, 0));
    ASSERT_EQ(ret, getDataPackStronghold(dp, 0, &x, &z), 0);
    freeDataPack(dp);
    return ret;
}

static int test_vanilla_pools(void)
{
    DataPack *dp = profile("{\"packs\":[{"
        "\"data/minecraft/worldgen/template_pool/trail_ruins/tower.json\":{\"elements\":["
        "{\"weight\":1,\"element\":{\"element_type\":\"minecraft:empty_pool_element\"}}]}}]}", 1);
    if (!dp) return 1;
    int ret = 0;
    ASSERT_EQ(ret, getDataPackWarnings(dp), 0u);
    // This vanilla start is normally viable for seed 12345.
    ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Trail_Ruins, 1328, 336), 0);
    freeDataPack(dp);

    dp = profile("{\"packs\":[{\"data/minecraft/worldgen/structure_set/abandoned_camp.json\":"
        "{\"placement\":{" SPREAD "},\"structures\":["
        "{\"structure\":\"minecraft:abandoned_camp_forest\",\"weight\":1}]},"
        "\"data/minecraft/dimension/overworld.json\":{\"generator\":{\"type\":\"noise\","
        "\"biome_source\":{\"type\":\"fixed\",\"biome\":\"forest\"}}}}]}", 1);
    if (!dp) return 1;
    ASSERT_EQ(ret, getDataPackWarnings(dp), 0u);
    ASSERT_EQ(ret, getDataPackStructureCount(dp), 1);
    ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Abandoned_Camp, 0, 0), 0);
    ASSERT_EQ(ret, getDataPackStarts(dp, -256, -256, 255, 255, -1, NULL, 0), 16);
    freeDataPack(dp);
    return ret;
}

static int test_camp_biomes(void)
{
    // The tent selected for (2976, -1152) is six blocks wide. Its center
    // is in forest even though the chunk origin is in taiga.
    const struct { int x, z, biome; } cases[] = {
        {2976, -1152, forest}, {-4096, -3328, savanna}, {3120, 1536, taiga},
        {-1968, -816, 0}, {256, -3488, 0},
    };
    DataPack *dp = profile("{\"packs\":[{\"data/minecraft/worldgen/structure_set/abandoned_camp.json\":"
        "{\"placement\":{\"type\":\"random_spread\",\"spacing\":37,\"separation\":8,\"salt\":91231127},"
        "\"structures\":[{\"structure\":\"minecraft:abandoned_camp_taiga\",\"weight\":1},"
        "{\"structure\":\"minecraft:abandoned_camp_savanna\",\"weight\":1},"
        "{\"structure\":\"minecraft:abandoned_camp_forest\",\"weight\":1}]}}]}", 1);
    if (!dp) return 1;
    int ret = 0;
    Generator g;
    setupGenerator(&g, MC_26_4, 0);
    applySeed(&g, DIM_OVERWORLD, 12345);
    for (size_t i = 0; i < sizeof(cases)/sizeof(*cases); i++) {
        int x = cases[i].x, z = cases[i].z, id = cases[i].biome;
        ASSERT_EQ(ret, isViableStructurePos(Abandoned_Camp, &g, x, z, 0), id);
        ASSERT_EQ(ret, isViableStructurePos(Abandoned_Camp, &g, x+15, z+15, 0), id);
        DataPackStart at;
        int n = getDataPackStarts(dp, x, z, x, z, -1, &at, 1);
        ASSERT_EQ(ret, n, id != 0);
        if (n == 1)
            ASSERT_EQ(ret, at.structure, id == taiga ? 0 : id == savanna ? 1 : 2);
    }
    Pos3 center;
    ASSERT_NONZERO(ret, getJigsawStart(&center, Abandoned_Camp, NULL, MC_26_3, 12345, 2976, -1152, NULL));
    ASSERT_EQ(ret, center.x, 2973);
    ASSERT_EQ(ret, center.y, 70);
    ASSERT_EQ(ret, center.z, -1155);
    ASSERT_EQ(ret, getJigsawStart(&center, Abandoned_Camp, NULL, MC_26_2, 12345, 0, 0, NULL), 0);
    freeDataPack(dp);
    return ret;
}

static int test_mixed_codecs(void)
{
    const char *json = "{\"packs\":[{" FIXED "," ENTRY("one","plains") "," POOL ","
        "\"data/p/worldgen/structure/two.json\":{\"type\":\"example:runtime_only\","
        "\"biomes\":\"plains\"}," SELECT("mixed", SPREAD) ","
        "\"data/p/worldgen/structure_set/standard.json\":{\"placement\":{" SPREAD "},"
        "\"structures\":[{\"structure\":\"p:one\",\"weight\":1}]}}]}";
    DataPack *dp = profile(json, 1);
    if (!dp) return 1;
    int ret = 0;
    ASSERT_EQ(ret, getDataPackWarnings(dp), (unsigned)DP_PLACEMENT);
    ASSERT_EQ(ret, getDataPackStructureCount(dp), 1);
    ASSERT_EQ(ret, getDataPackStarts(dp, -256, -256, 255, 255, -1, NULL, 0), 16);
    freeDataPack(dp);
    return ret;
}

static int test_start_overrides(void)
{
    int ret = 0;
    // A data-defined vanilla temperature makes Y=64 a cave biome here.
    DataPack *dp = profile("{\"packs\":[{\"data/minecraft/worldgen/noise/temperature.json\":"
        "{\"base_octave\":-10,\"octave_count\":6,\"base_amplitude\":1.2453007926713473,"
        "\"amplitude_modifiers\":[1.5,0,1,0,0,0]}}]}", 1);
    if (!dp) return 1;
    ASSERT_TRUE(ret, isViableDataPackStructurePos(dp, Desert_Pyramid, 13952, -7568));
    freeDataPack(dp);

    // The vanilla pool must pick up template-only overrides as well.
#define TOWER(N) "\"data/minecraft/structure/trail_ruins/tower/tower_" #N ".nbt\":[33,13,33]"
    dp = profile("{\"packs\":[{" TOWER(1) "," TOWER(2) "," TOWER(3) "," TOWER(4) "," TOWER(5) "}]}", 1);
#undef TOWER
    if (!dp) return 1;
    ASSERT_EQ(ret, getDataPackWarnings(dp), 0u);
    ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Trail_Ruins, -3360, 2416), 0);
    freeDataPack(dp);

    // A matching center cannot substitute for the surrounding biome tag.
    dp = profile("{\"packs\":[{\"data/minecraft/dimension/overworld.json\":{\"generator\":{"
        "\"type\":\"noise\",\"biome_source\":{\"type\":\"fixed\",\"biome\":\"deep_ocean\"}}},"
        "\"data/minecraft/tags/worldgen/biome/required_ocean_monument_surrounding.json\":"
        "{\"replace\":true,\"values\":[\"river\"]}}]}", 1);
    if (!dp) return 1;
    ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Monument, 0, 0), 0);
    freeDataPack(dp);
    return ret;
}

int main(void)
{
    int ret = test_weighted(0,0) + test_weighted(1,0) + test_weighted(0,1);
    ret += test_exclusion() + test_rings() + test_vanilla_tags() + test_inherited_tags();
    ret += test_start_overrides() + test_vanilla_pools() + test_camp_biomes() + test_mixed_codecs();
    ret += check_ring_windows(MC_1_19_2) + check_ring_windows(MC_26_4);
    return ret != 0;
}
