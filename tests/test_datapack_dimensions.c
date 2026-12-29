#include "testing.h"
#include "../datapack.h"

#define POINT(NAME,T) "{\"biome\":\"" NAME "\",\"parameters\":{\"temperature\":" #T \
    ",\"humidity\":0,\"continentalness\":0,\"erosion\":0,\"depth\":0,\"weirdness\":0,\"offset\":0}}"
#define SOURCE "{\"type\":\"multi_noise\",\"biomes\":[" \
    POINT("demo:cold",-0.5) "," POINT("demo:warm",0.5) "]}"
#define DIMENSION(NAME) "\"data/minecraft/dimension/" NAME ".json\":{\"generator\":{" \
    "\"type\":\"minecraft:noise\",\"biome_source\":" SOURCE "}}"
#define NOISE(NAME) "\"data/minecraft/worldgen/noise_settings/" NAME ".json\":"
#define ROUTER(NAME) NOISE(NAME) "{\"noise_router\":"
#define BIOMES "\"data/demo/worldgen/biome/cold.json\":{\"effects\":{\"grass_color\":1}}," \
    "\"data/demo/worldgen/biome/warm.json\":{}"
#define COLORS "\"data/c/worldgen/biome_colors.json\":"
#define CHANNELS(R,G,B) "{\"r\":" #R ",\"g\":" #G ",\"b\":" #B "}"
#define PACK(DATA) "{\"packs\":[{" DATA "}]}"
#define DENSITY(NAME) "\"data/demo/worldgen/density_function/" NAME ".json\":"

static DataPack *load(const char *json)
{
    char error[256];
    DataPack *dp = loadDataPack(MC_26_4, 0, json, error, sizeof(error));
    if (!dp) fprintf(stderr, "Could not load dimensions: %s\n", error);
    return dp;
}

static int test_positions(void)
{
    // Shared references must be evaluated at the actual block position of
    // each slice. Both axes use deliberately non-quart slice coordinates.
    DataPack *dp = load(PACK(BIOMES "," DIMENSION("the_nether") "," DIMENSION("the_end") ","
        COLORS "{\"demo:cold\":" CHANNELS(7,8,9) ",\"demo:warm\":" CHANNELS(4,5,6) "},"
        DENSITY("height") "\"minecraft:y\","
        ROUTER("nether") "{\"temperature\":{\"type\":\"sub\",\"left\":\"demo:height\","
        "\"right\":{\"type\":\"slice\",\"axis\":\"y\",\"coordinate\":65,\"input\":\"demo:height\"}}}},"
        ROUTER("end") "{\"temperature\":{\"type\":\"sub\",\"left\":2,\"right\":{\"type\":\"slice\","
        "\"axis\":\"y\",\"coordinate\":7,\"input\":{\"type\":\"distance_to_point\","
        "\"metric\":\"euclidean\",\"point\":[0,7,0]}}}}}"
        "},{" COLORS "{\"demo:cold\":" CHANNELS(1,2,3) "}"));
    if (!dp) return 1;
    int ret = 0;
    ASSERT_EQ(ret, getDataPackWarnings(dp), 0u);
    ASSERT_EQ(ret, hasDataPackBiomeSource(dp, DIM_OVERWORLD), 0);
    ASSERT_TRUE(ret, hasDataPackBiomeSource(dp, DIM_NETHER));
    ASSERT_TRUE(ret, hasDataPackBiomeSource(dp, DIM_END));
    for (int seed = -1; seed <= 1; seed++) {
        ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_NETHER, seed));
        int cold = getDataPackBiomeAt(dp, 4, 0, 16, 0);
        int warm = getDataPackBiomeAt(dp, 4, 0, 17, 0);
        uint32_t rgb = 0;
        const char *name = getDataPackBiomeName(dp, cold, &rgb);
        ASSERT_TRUE(ret, name && strcmp(name, "demo:cold") == 0);
        ASSERT_EQ(ret, rgb, 0x010203u);
        name = getDataPackBiomeName(dp, warm, &rgb);
        ASSERT_TRUE(ret, name && strcmp(name, "demo:warm") == 0);
        ASSERT_EQ(ret, rgb, 0x040506u);
        ASSERT_EQ(ret, getDataPackBiomeDims(dp, cold), 5u);
        ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_END, seed));
        ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 12, 0), warm);
        ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, -1, 12, 0), cold);
        ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 12, 1), cold);
    }
    freeDataPack(dp);
    return ret;
}

static int test_default_sources(void)
{
    // Named vanilla presets can use replacement climate functions without
    // declaring a new list of biomes.
    DataPack *dp = load(PACK(ROUTER("nether") "{\"temperature\":0.4,\"vegetation\":0}},"
        ROUTER("end") "{\"erosion\":{\"type\":\"gradient\",\"axis\":\"x\","
        "\"from_coordinate\":-100,\"from_value\":-0.5,\"to_coordinate\":100,\"to_value\":0.5}}}"));
    if (!dp) return 1;
    int ret = 0;
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_NETHER, 1));
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 1, -234, 55, 332), crimson_forest);
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_END, 1));
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 256, 16, 0), the_end);
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 260, 16, 0), end_highlands);
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, -260, 16, 0), small_end_islands);
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 16, 350), end_midlands);
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, -8, 16, 350), end_barrens);
    freeDataPack(dp);
    return ret;
}

static int test_noise_bindings(void)
{
    // The same named noise has a legacy Nether binding and a regular End
    // binding. Switching dimensions and reseeding must not mix these streams.
    DataPack *dp = load(PACK(BIOMES "," DIMENSION("the_nether") "," DIMENSION("the_end") ","
        DENSITY("heat") "{\"type\":\"noise\",\"noise\":\"temperature\",\"xz_scale\":0.25,\"y_scale\":0},"
        NOISE("nether") "{\"legacy_random_source\":true,\"noise_router\":{\"temperature\":\"demo:heat\"}},"
        ROUTER("end") "{\"temperature\":\"demo:heat\",\"erosion\":0,\"vegetation\":"
        "{\"type\":\"noise\",\"noise\":\"vegetation\",\"xz_scale\":1500,\"y_scale\":64}}}"));
    if (!dp) return 1;
    int ret = 0, mismatches = 0, compared = 0;
    Generator g;
    setupGenerator(&g, MC_26_4, 0);
    for (int seed = -1; seed <= 1; seed++) {
        for (int dim = -1; dim <= 1; dim += 2) {
            applySeed(&g, dim == DIM_NETHER ? DIM_NETHER : DIM_OVERWORLD, seed);
            ASSERT_TRUE(ret, applyDataPackSeed(dp, dim, seed));
            for (int i = -64; i <= 64; i++) {
                const DoublePerlinNoise *noise = dim == DIM_NETHER ?
                    &g.nn.temperature : &g.bn.climate[NP_TEMPERATURE];
                int x = 101 * i, z = 179 * i;
                double heat = sampleDoublePerlin(noise, x, 0, z);
                if (heat < 0.0002 && heat > -0.0002) continue;
                int id = getDataPackBiomeAt(dp, 4, x, 16, z);
                const char *actual = getDataPackBiomeName(dp, id, NULL);
                mismatches += !actual || strcmp(actual, heat < 0 ? "demo:cold" : "demo:warm");
                compared++;
            }
            ASSERT_TRUE(ret, getDataPackBiomeAt(dp, 4, -7499999, 160, 7499999) != none);
        }
    }
    ASSERT_TRUE(ret, compared > 750);
    ASSERT_EQ(ret, mismatches, 0);
    freeDataPack(dp);
    return ret;
}

static int compareSlice(DataPack *dp, int x, int y, int z, int step)
{
    enum { WIDTH = 67, HEIGHT = 19 };
    int cells[WIDTH*HEIGHT];
    if (!sampleDataPackSlice(dp, cells, x, y, z, WIDTH, HEIGHT, step)) return 1;
    int mismatches = 0;
    for (int j = 0; j < HEIGHT; j++) {
        for (int i = 0; i < WIDTH; i++) {
            int id = getDataPackBiomeAt(dp, 1, (x+i)*step+step/2, y, (z+j)*step+step/2);
            mismatches += id != cells[j*WIDTH+i];
        }
    }
    return mismatches;
}

static int test_slices(void)
{
    DataPack *dp = load(PACK(BIOMES "," DIMENSION("overworld") "," DIMENSION("the_nether") ","
        ROUTER("overworld") "{\"temperature\":{\"type\":\"gradient\",\"axis\":\"y\","
        "\"from_coordinate\":-4,\"to_coordinate\":0,\"from_value\":-1,\"to_value\":1}}},"
        "\"data/minecraft/dimension/the_end.json\":{\"generator\":{\"type\":\"noise\","
        "\"biome_source\":{\"type\":\"fixed\",\"biome\":\"demo:cold\"}}}"));
    if (!dp) return 1;
    int output, ret = 0;
    ASSERT_EQ(ret, sampleDataPackSlice(dp, &output, 0, 0, 0, 1, 1, 1), 0);
    for (int dim = -1; dim <= 1; dim++) {
        ASSERT_TRUE(ret, applyDataPackSeed(dp, dim, 12345));
        for (int step = 1; step <= 4; step++) {
            ASSERT_EQ(ret, compareSlice(dp, -32, 0, -9, step), 0);
            ASSERT_EQ(ret, compareSlice(dp, -121, -2, 292, step), 0);
        }
        ASSERT_EQ(ret, compareSlice(dp, -400, 13, -130, 16), 0);
        ASSERT_EQ(ret, compareSlice(dp, 1500, 113, -1200, 256), 0);
    }
    ASSERT_EQ(ret, sampleDataPackSlice(dp, NULL, 0, 0, 0, 1, 1, 1), 0);
    ASSERT_EQ(ret, sampleDataPackSlice(dp, &output, 0, 0, 0, 1, 1, 0), 0);
    ASSERT_EQ(ret, sampleDataPackSlice(dp, &output, 1, 0, 0, 0, 1, 1), 0);
    ASSERT_EQ(ret, sampleDataPackSlice(dp, &output, INT32_MAX, 0, 0, 1, 1, INT32_MAX), 0);
    ASSERT_EQ(ret, sampleDataPackSlice(dp, &output, -31000001, 0, 0, 1, 1, 1), 0);
    ASSERT_EQ(ret, sampleDataPackSlice(dp, &output, 0, 100000, 0, 1, 1, 1), 0);
    freeDataPack(dp);
    return ret;
}

static int test_nether_selection(void)
{
#define WASTES "\"data/minecraft/dimension/the_nether.json\":{\"generator\":{\"type\":\"noise\"," \
    "\"biome_source\":{\"type\":\"fixed\",\"biome\":\"nether_wastes\"}}}"
#define EMPTY_TAG(ID) "\"data/minecraft/tags/worldgen/biome/has_structure/" ID ".json\":" \
    "{\"replace\":true,\"values\":[]}"
    const char *cases[] = {
        PACK(WASTES),
        PACK(WASTES "," EMPTY_TAG("nether_fortress")),
        PACK(WASTES "," EMPTY_TAG("bastion_remnant")),
    };
    int ret = 0;
    for (int i = 0; i < 3; i++) {
        DataPack *dp = load(cases[i]);
        if (!dp) return 1;
        Pos p;
        ASSERT_EQ(ret, getDataPackStructurePos(dp, Fortress, 0, 0, &p), 0);
        ASSERT_NONZERO(ret, applyDataPackSeed(dp, DIM_NETHER, 12345));
        for (int j = -16; j < 16; j++) {
            Pos a, b;
            // A fortress normally has weight 2 and a bastion has weight 3.
            // With one empty tag the other member wins every failed draw.
            int first = getStructurePos(Bastion, MC_26_4, 12345, j, -j, &p);
            int bastion = i == 0 ? first : i == 1;
            ASSERT_NONZERO(ret, getDataPackStructurePos(dp, Fortress, j, -j, &a));
            ASSERT_NONZERO(ret, getDataPackStructurePos(dp, Bastion, j, -j, &b));
            ASSERT_EQ(ret, a.x, b.x);
            ASSERT_EQ(ret, a.z, b.z);
            ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Fortress, a.x, a.z), !bastion);
            ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Bastion, b.x, b.z), bastion);
        }
        freeDataPack(dp);
    }
    DataPack *dp = load(PACK(EMPTY_TAG("nether_fossil")));
    if (!dp) return 1;
    ASSERT_NONZERO(ret, applyDataPackSeed(dp, DIM_NETHER, 12345));
    ASSERT_EQ(ret, isViableDataPackFeatureBiome(dp, Nether_Fossil, soul_sand_valley), 0);
    ASSERT_EQ(ret, isViableDataPackFeatureBiome(dp, Nether_Fossil, none), 0);
    ASSERT_EQ(ret, isViableDataPackFeatureBiome(dp, Bastion, soul_sand_valley), 1);
    freeDataPack(dp);
    return ret;
#undef EMPTY_TAG
#undef WASTES
}

static int test_work_limit(void)
{
    char json[8192], error[256];
    int n = snprintf(json, sizeof(json), "{\"packs\":[{" DENSITY("f0") "1,");
    for (int i = 1; i <= 16; i++) {
        n += snprintf(json+n, sizeof(json)-n, DENSITY("f%d")
            "{\"type\":\"add\",\"left\":{\"type\":\"slice\",\"axis\":\"x\","
            "\"coordinate\":0,\"input\":\"demo:f%d\"},\"right\":{\"type\":\"slice\","
            "\"axis\":\"x\",\"coordinate\":1,\"input\":\"demo:f%d\"}},", i, i-1, i-1);
    }
    snprintf(json+n, sizeof(json)-n, ROUTER("overworld") "{\"temperature\":\"demo:f16\"}}}]}");
    DataPack *dp = loadDataPack(MC_26_4, 0, json, error, sizeof(error));
    int ret = 0;
    ASSERT_TRUE(ret, !dp && strstr(error, "sampling limit"));
    freeDataPack(dp);
    return ret;
}

static int test_start_heights(void)
{
#define START(POOL,HEIGHT) "\"data/demo/worldgen/structure/check.json\":{\"type\":\"jigsaw\"," \
    "\"biomes\":\"demo:warm\",\"start_pool\":\"" POOL "\",\"start_height\":" HEIGHT "}," \
    "\"data/demo/worldgen/structure_set/check.json\":{\"structures\":[{" \
    "\"structure\":\"demo:check\",\"weight\":1}],\"placement\":{\"type\":\"random_spread\"," \
    "\"spacing\":1,\"separation\":0,\"salt\":1}}"
#define TEMP_AT(Y) "{\"temperature\":{\"type\":\"sub\",\"left\":\"minecraft:y\",\"right\":" #Y "}}}"
#define NETHER_CHECK(H) PACK(BIOMES "," DIMENSION("the_nether") "," ROUTER("nether") TEMP_AT(32) "," \
    START("minecraft:bastion/starts",H))
    const char *cases[] = {
        NETHER_CHECK("{\"above_bottom\":64}"),
        NETHER_CHECK("{\"below_top\":112}"),
        NETHER_CHECK("{\"type\":\"uniform\",\"min_inclusive\":{\"above_bottom\":64},"
            "\"max_inclusive\":{\"below_top\":63}}"),
        PACK(BIOMES "," DIMENSION("overworld") "," ROUTER("overworld") TEMP_AT(0) ","
            START("minecraft:trial_chambers/chamber/end",
                "{\"type\":\"uniform\",\"min_inclusive\":{\"absolute\":-40},"
                "\"max_inclusive\":{\"absolute\":-20}},\"project_start_to_heightmap\":\"WORLD_SURFACE_WG\""))
    };
#undef NETHER_CHECK
#undef TEMP_AT
#undef START
    int ret = 0;
    for (int i = 0; i < 4; i++) {
        DataPack *dp = load(cases[i]);
        if (!dp) return 1;
        ASSERT_NONZERO(ret, applyDataPackSeed(dp, i < 3 ? DIM_NETHER : DIM_OVERWORLD, 12345));
        ASSERT_EQ(ret, getDataPackWarnings(dp), 0u);
        ASSERT_EQ(ret, getDataPackStarts(dp, 0, 0, 15, 15, -1, NULL, 0), i != 1);
        freeDataPack(dp);
    }
    return ret;
}

int main(void)
{
    return (test_start_heights() + test_positions() + test_default_sources() + test_nether_selection() +
        test_noise_bindings() + test_slices() + test_work_limit()) != 0;
}
