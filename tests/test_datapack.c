#include "testing.h"
#include "../datapack.h"
#include "../loot/cjson/cJSON.h"
#include <string.h>
#include "../finders.h"
#include "../features/jigsaw.h"
#include <stdlib.h>

#define PRESET "\"data/minecraft/worldgen/world_preset/normal.json\":{\"dimensions\":{" \
    "\"minecraft:overworld\":{\"generator\":{\"type\":\"minecraft:noise\",\"biome_source\":"
#define FIXED PRESET "{\"type\":\"minecraft:fixed\",\"biome\":\"test:steppe\"}}}}}"
#define BIOME "\"data/test/worldgen/biome/steppe.json\":{\"effects\":{\"grass_color\":\"#76b6cd\"}}"
#define POINT(NAME,T,H,C,E,D,W) "{\"biome\":\"" NAME "\",\"parameters\":{" \
    "\"temperature\":" #T ",\"humidity\":" #H ",\"continentalness\":" #C \
    ",\"erosion\":" #E ",\"depth\":" #D ",\"weirdness\":" #W ",\"offset\":0}}"
#define SOURCE PRESET "{\"type\":\"minecraft:multi_noise\",\"biomes\":[" \
    POINT("test:steppe",-0.35,-0.15,0.05,-0.1,0,0.22) "," \
    POINT("test:sun_hills",0.35,0.15,0.05,-0.1,0,0.22) "," \
    POINT("minecraft:plains",0,0,-0.35,0.1,0.15,-0.1) "]}}}}}"
#define STRUCTURE "\"data/test/worldgen/structure/cold_ruins.json\":{\"type\":\"minecraft:jigsaw\"," \
    "\"start_pool\":\"minecraft:trail_ruins/tower\",\"start_height\":{\"absolute\":-15}," \
    "\"project_start_to_heightmap\":\"WORLD_SURFACE_WG\",\"biomes\":\"test:steppe\"}"
#define SET "\"data/test/worldgen/structure_set/cold_ruins.json\":{\"placement\":{" \
    "\"type\":\"minecraft:random_spread\",\"salt\":83469867,\"spacing\":28,\"separation\":8}," \
    "\"structures\":[{\"structure\":\"test:cold_ruins\",\"weight\":1}]}"
#define PROBE BIOME "," SOURCE ",\"data/test/worldgen/biome/sun_hills.json\":{}," STRUCTURE "," SET
#define ROUTER "\"data/minecraft/worldgen/noise_settings/overworld.json\":{\"noise_router\":"
#define PACK(ITEMS) "{\"packs\":[{" ITEMS "}]}"
#define TAG "\"data/test/tags/worldgen/biome/frost.json\":"
#define COLD "\"data/test/worldgen/structure/cold_ruins.json\":"

static DataPack *load(const char *json)
{
    char error[320];
    DataPack *dp = loadDataPack(MC_26_4, 0, json, error, sizeof(error));
    if (!dp) fprintf(stderr, "Unexpected load failure: %s\n", error);
    return dp;
}

static int biomeId(const DataPack *dp, const char *name)
{
    for (int i = 0; i < 256; i++) {
        const char *id = getDataPackBiomeName(dp, i, NULL);
        if (id && strcmp(id, name) == 0) return i;
    }
    return none;
}

// Two weighted template widths reproduce the five vanilla tower choices.
#define TOWERS "\"data/minecraft/worldgen/template_pool/trail_ruins/tower.json\":{\"elements\":[" \
    "{\"weight\":2,\"element\":{\"element_type\":\"single_pool_element\",\"location\":\"test:a\"}}," \
    "{\"weight\":3,\"element\":{\"element_type\":\"single_pool_element\",\"location\":\"test:b\"}}]}," \
    "\"data/test/structure/a.nbt\":[5,13,5],\"data/test/structure/b.nbt\":[7,13,7]"

static int test_probe(int warm, int custom)
{
    const char *json = warm ? PACK(PROBE "," ROUTER "{\"temperature\":0.8}}") :
        custom ? PACK(PROBE "," TOWERS) : PACK(PROBE);
    DataPack *dp = load(json);
    if (!dp) return 1;
    int ret = 0;
    ASSERT_EQ(ret, getDataPackWarnings(dp), 0u);
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 0, 0), none);
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 12345));
    ASSERT_TRUE(ret, hasDataPackBiomeSource(dp, DIM_OVERWORLD));
    ASSERT_EQ(ret, hasDataPackBiomeSource(dp, DIM_NETHER), 0);
    int frost = biomeId(dp, "test:steppe"), sun = biomeId(dp, "test:sun_hills");
    if (frost == none || sun == none) { freeDataPack(dp); return 1; }
    uint32_t color;
    getDataPackBiomeName(dp, frost, &color);
    ASSERT_EQ(ret, color, 0x76b6cdu);
    ASSERT_EQ(ret, getDataPackBiomeDims(dp, frost), 2u);
    ASSERT_EQ(ret, isDataPackStructureEstimated(dp, 0), 0);
    int counts[256] = {0};
    for (int z = -32; z < 32; z++) {
        for (int x = -32; x < 32; x++) {
            for (int y = -4; y <= 16; y += 20) {
                int id = getDataPackBiomeAt(dp, 4, 32*x, y, 32*z);
                if ((unsigned)id < 256) counts[id]++;
            }
        }
    }
    ASSERT_EQ(ret, counts[frost], warm ? 0 : 3025);
    ASSERT_EQ(ret, counts[sun], warm ? 7237 : 2168);
    ASSERT_EQ(ret, counts[plains], warm ? 955 : 2999);
    ASSERT_EQ(ret, getDataPackStructureCount(dp), 1);
    ASSERT_EQ(ret, getDataPackStructureDims(dp, 0), 2u);
    ASSERT_TRUE(ret, !strcmp(getDataPackStructureName(dp, 0), "test:cold_ruins"));
    DataPackStart starts[256];
    int n = getDataPackStarts(dp, -3584, -3584, 3583, 3583, -1, starts, 256);
    ASSERT_EQ(ret, n, warm ? 0 : 115);
    int near = 0;
    for (int i = 0; i < n && i < 256; i++) {
        int x = starts[i].x, z = starts[i].z;
        Pos3 pos;
        ASSERT_TRUE(ret, getJigsawStart(&pos, Trail_Ruins, NULL, MC_26_4, 12345, x, z, NULL));
        int id = getDataPackBiomeAt(dp, 4, pos.x>>2, pos.y>>2, pos.z>>2);
        ASSERT_EQ(ret, id, frost);
        near += (x == -224 && z == 528) || (x == 256 && z == 608);
    }
    ASSERT_EQ(ret, near, warm ? 0 : 2);
    ASSERT_EQ(ret, getDataPackStarts(dp, -224, 528, -224, 528, 0, NULL, 0), !warm);
    ASSERT_EQ(ret, getDataPackStarts(dp, 0, 0, 1, 1, 1, NULL, 0), -1);
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_NETHER, 12345));
    ASSERT_EQ(ret, getDataPackStarts(dp, -3584, -3584, 3583, 3583, -1, NULL, 0), 0);
    freeDataPack(dp);
    return ret;
}

static int test_ordered_tags(void)
{
    const char *json = PACK(BIOME "," FIXED "," SET ","
        COLD "{\"type\":\"minecraft:jigsaw\",\"start_pool\":\"test:root\","
        "\"start_height\":{\"absolute\":-15},\"biomes\":\"#test:allowed\"},"
        "\"data/test/worldgen/template_pool/root.json\":{\"elements\":[{\"weight\":1,\"element\":{"
        "\"element_type\":\"minecraft:single_pool_element\",\"location\":\"test:house\"}}]},"
        "\"data/test/structure/house.nbt\":[9,8,7],"
        "\"data/test/tags/worldgen/biome/allowed.json\":{\"values\":[\"#test:frost\"]},"
        TAG "{\"values\":[\"minecraft:plains\"]}},{"
        TAG "{\"values\":[\"test:steppe\",{\"id\":\"#test:optional\",\"required\":false}]},"
        "\"data/test/worldgen/biome/steppe.json\":{\"effects\":{\"grass_color\":42}}");
    DataPack *dp = load(json);
    if (!dp) return 1;
    int ret = 0;
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 12345));
    uint32_t rgb = 0;
    int id = getDataPackBiomeAt(dp, 1, -35, 63, 99);
    ASSERT_TRUE(ret, getDataPackBiomeName(dp, id, &rgb) != NULL);
    ASSERT_EQ(ret, rgb, 42u);
    ASSERT_EQ(ret, getDataPackWarnings(dp), 0u);
    ASSERT_EQ(ret, getDataPackStarts(dp, -3584, -3584, 3583, 3583, -1, NULL, 0), 256);
    ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Trail_Ruins, 1328, 336), 0);
    freeDataPack(dp);

    dp = load(PACK(BIOME "," FIXED "," SET "," STRUCTURE ","
        TAG "{\"values\":[\"test:steppe\"]}},{" TAG "{\"replace\":true,\"values\":[\"plains\"]},"
        COLD "{\"type\":\"jigsaw\",\"start_pool\":\"trail_ruins/tower\","
        "\"start_height\":{\"absolute\":10},\"biomes\":\"#test:frost\"}"));
    if (!dp) return 1;
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 12345));
    ASSERT_EQ(ret, getDataPackStarts(dp, -3584, -3584, 3583, 3583, -1, NULL, 0), 0);
    freeDataPack(dp);
    return ret;
}

#define TEMP_NOISE "\"data/minecraft/worldgen/noise/temperature.json\":"
#define MODERN_TEMP TEMP_NOISE "{\"base_octave\":-10,\"octave_count\":6," \
    "\"base_amplitude\":1.2453007926713473,\"amplitude_modifiers\":[1.5,0,1,0,0,0]}"

static int check_temperature(int mc, const char *overrides)
{
    int ret = 0;
    // A data-defined vanilla temperature must use the same resource salt,
    // octave sequence and shifted coordinates as cubiomes itself.
    char error[320];
    DataPack *dp = loadDataPack(mc, 0, overrides, error, sizeof(error));
    if (!dp) { fprintf(stderr, "%s\n", error); return 1; }
    for (int seed = -1; seed <= 1; seed++) {
        Generator g;
        setupGenerator(&g, mc, 0);
        applySeed(&g, DIM_OVERWORLD, seed);
        ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, seed));
        int mismatch = 0;
        for (int i = -100; i < 100; i++) {
            int x = i*37, y = (i%30)+16, z = -i*51;
            mismatch += getDataPackBiomeAt(dp, 4, x, y, z) != getBiomeAt(&g, 4, x, y, z);
            mismatch += getDataPackBiomeAt(dp, 1, x, y, z) != getBiomeAt(&g, 1, x, y, z);
        }
        ASSERT_EQ(ret, mismatch, 0);
    }
    freeDataPack(dp);
    return ret;
}

static int test_vanilla(void)
{
    int ret = check_temperature(MC_26_2, PACK(TEMP_NOISE
        "{\"firstOctave\":-10,\"amplitudes\":[1.5,0,1,0,0,0]}"));
    ret += check_temperature(MC_26_3, PACK(MODERN_TEMP));
    ret += check_temperature(MC_26_4, PACK(MODERN_TEMP ","
        "\"data/minecraft/worldgen/density_function/shift_x.json\":"
        "{\"type\":\"cache\",\"input\":{\"type\":\"shift_a\",\"noise\":\"offset\"}},"
        ROUTER "{\"temperature\":{\"type\":\"noise\",\"noise\":\"temperature\","
        "\"shift_x\":\"shift_x\",\"shift_z\":\"shift_z\",\"xz_scale\":0.25,\"y_scale\":0}}}"));
    ret += check_temperature(MC_26_4, PACK(TEMP_NOISE
        "{\"base_octave\":-10,\"octave_count\":6,\"amplitude_modifiers\":[1.5,0,1,0,0,0],"
        "\"normalize\":\"legacy\"}"));
    DataPack *dp = load(PACK(""));
    if (!dp) return 1;
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 12345));
    ASSERT_TRUE(ret, isViableDataPackStructurePos(dp, Trail_Ruins, 1328, 336));
    ASSERT_EQ(ret, isViableDataPackStructurePos(dp, Trail_Ruins, 608, 32), 0);
    freeDataPack(dp);
    return ret;
}

static int test_partial_router(void)
{
    // At block Y=64 the vertical gradient contributes 0.5. Replacing the
    // offset removes the entire spline and its vertical bias.
    const char *json = PACK(BIOME "," PRESET "{\"type\":\"multi_noise\",\"biomes\":["
        POINT("test:steppe",0,0,0,0,0.5,0) "," POINT("minecraft:plains",0,0,0,0,0,0)
        "]}}}}},\"data/minecraft/worldgen/density_function/overworld/offset.json\":0,"
        STRUCTURE "," SET);
    DataPack *dp = load(json);
    if (!dp) return 1;
    int ret = 0;
    ASSERT_EQ(ret, getDataPackWarnings(dp), (unsigned)DP_TERRAIN);
    ASSERT_TRUE(ret, isDataPackStructureEstimated(dp, 0));
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 42));
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 16, 0), biomeId(dp, "test:steppe"));
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 32, 0), plains);
    freeDataPack(dp);

    // A terrain-only override must not force a different biome sampler.
    dp = load(PACK("\"data/minecraft/worldgen/density_function/overworld/final_density.json\":0"));
    if (!dp) return 1;
    ASSERT_EQ(ret, getDataPackWarnings(dp), (unsigned)DP_TERRAIN);
    ASSERT_EQ(ret, hasDataPackBiomeSource(dp, DIM_OVERWORLD), 0);
    freeDataPack(dp);
    return ret;
}

static int test_modern_climate(void)
{
    // On either side of X=0, select a temperature by a different expression.
    // Test both the equality case and conversion from quart to block X.
    const char *json = PACK(BIOME "," PRESET "{\"type\":\"multi_noise\",\"biomes\":["
        POINT("test:steppe",-0.5,0,0,0,0,0) "," POINT("minecraft:plains",0.5,0,0,0,0,0)
        "]}}}}}," ROUTER "{\"temperature\":{\"type\":\"interval_select\","
        "\"input\":{\"type\":\"gradient\",\"axis\":\"x\",\"from_coordinate\":-8,"
        "\"to_coordinate\":8,\"from_value\":-1,\"to_value\":1},"
        "\"thresholds\":[0,0.5],\"functions\":[{\"type\":\"negate\",\"input\":0.5},"
        "{\"type\":\"div\",\"left\":1,\"right\":2},{\"type\":\"lerp\",\"alpha\":0.25,"
        "\"first\":{\"type\":\"sub\",\"left\":0,\"right\":1},\"second\":1}]}}}");
    DataPack *dp = load(json);
    if (!dp) return 1;
    int ret = 0;
    int id = biomeId(dp, "test:steppe");
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 42));
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, -1, 16, 0), id);
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 16, 0), plains);
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 1, 16, 0), id);
    freeDataPack(dp);
    return ret;
}

static int test_edges(void)
{
    // At t=0 the first upper bound is exclusive in 26.4. Earlier versions
    // tie on these two ranges, where this profile prefers the first entry.
    const char *json = PACK(BIOME "," PRESET
        "{\"type\":\"multi_noise\",\"biomes\":["
        "{\"biome\":\"test:steppe\",\"parameters\":{\"temperature\":[-1,0],"
        "\"humidity\":0,\"continentalness\":0,\"erosion\":0,\"depth\":0,\"weirdness\":0,\"offset\":0}},"
        "{\"biome\":\"plains\",\"parameters\":{\"temperature\":[0,1],"
        "\"humidity\":0,\"continentalness\":0,\"erosion\":0,\"depth\":0,\"weirdness\":0,\"offset\":0}}"
        "]}}}}}," ROUTER "{\"temperature\":\"test:curve\"}},"
        "\"data/test/worldgen/density_function/curve.json\":{\"type\":\"spline\",\"spline\":{"
        "\"coordinate\":{\"type\":\"y_clamped_gradient\",\"from_y\":0,\"to_y\":128,"
        "\"from_value\":-1,\"to_value\":1},\"points\":["
        "{\"location\":-1,\"value\":-1,\"derivative\":1},"
        "{\"location\":0,\"value\":-0.5,\"derivative\":1},"
        "{\"location\":0,\"value\":0,\"derivative\":1},"
        "{\"location\":1,\"value\":1,\"derivative\":1}]}}");
    int ret = 0;
    for (int mc = MC_26_3; mc <= MC_26_4; mc++) {
        char error[320];
        DataPack *dp = loadDataPack(mc, 0, json, error, sizeof(error));
        if (!dp) { fprintf(stderr, "%s\n", error); return 1; }
        int id = biomeId(dp, "test:steppe");
        ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 42));
        ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 0, 0), id);
        ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 16, 0), mc == MC_26_4 ? plains : id);
        ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, 0, 32, 0), plains);
        freeDataPack(dp);
    }
    return ret;
}

static int test_default_parameters(void)
{
    DataPack *dp = load(PACK("\"data/minecraft/worldgen/biome/custom.json\":{},"
        "\"data/minecraft/worldgen/multi_noise_biome_source_parameter_list/overworld.json\":"
        "{\"biomes\":[" POINT("custom",0,0,0,0,0,0) "]},"
        "\"data/minecraft/worldgen/multi_noise_biome_source_parameter_list/nether.json\":"
        "{\"lithostitched:biomes\":[" POINT("minecraft:custom",0,0,0,0,0,0) "]}"));
    if (!dp) return 1;
    int ret = 0;
    int id = biomeId(dp, "minecraft:custom");
    ASSERT_TRUE(ret, id != none);
    ASSERT_EQ(ret, getDataPackBiomeDims(dp, id), 3u);
    ASSERT_EQ(ret, getDataPackWarnings(dp), 0u);
    for (int dim = DIM_NETHER; dim <= DIM_OVERWORLD; dim++) {
        ASSERT_TRUE(ret, applyDataPackSeed(dp, dim, 9));
        ASSERT_EQ(ret, getDataPackBiomeAt(dp, 4, -40, 12, 234), id);
    }
    freeDataPack(dp);
    return ret;
}

static int test_preset(void)
{
    const char *json = "{\"preset\":\"p:test\",\"packs\":[{" BIOME ","
        "\"data/p/worldgen/world_preset/test.json\":{\"dimensions\":{\"overworld\":{"
        "\"generator\":{\"type\":\"noise\",\"biome_source\":{\"type\":\"fixed\","
        "\"biome\":\"test:steppe\"}}}}},"
        "\"data/minecraft/dimension/overworld.json\":{\"generator\":{\"type\":\"noise\","
        "\"biome_source\":{\"type\":\"fixed\",\"biome\":\"desert\"}}}}],"
        "\"dimensions\":{\"minecraft:overworld\":{\"generator\":{\"type\":\"noise\","
        "\"biome_source\":{\"type\":\"fixed\",\"biome\":\"plains\"}}}}}";
    DataPack *dp = load(json);
    if (!dp) return 1;
    int ret = 0;
    ASSERT_TRUE(ret, applyDataPackSeed(dp, DIM_OVERWORLD, 0));
    ASSERT_EQ(ret, getDataPackBiomeAt(dp, 1, -1, 64, 1), plains);
    ASSERT_TRUE(ret, getDataPackWarnings(dp) & DP_INACTIVE);
    freeDataPack(dp);
    return ret;
}

static int invalid(const char *json, const char *part)
{
    char error[320];
    DataPack *dp = loadDataPack(MC_26_4, 0, json, error, sizeof(error));
    if (!dp && strstr(error, part)) return 0;
    fprintf(stderr, "Expected rejection containing %s, got %s\n", part, error);
    freeDataPack(dp);
    return 1;
}

static int test_resource_layout(void)
{
    int ret = 0;
    ASSERT_TRUE(ret, !getDataPackTemplateDirectory(MC_1_17));
    ASSERT_TRUE(ret, !strcmp(getDataPackTemplateDirectory(MC_1_20), "structures"));
    ASSERT_TRUE(ret, !strcmp(getDataPackTemplateDirectory(MC_1_21_1), "structure"));
    static const struct { int release, expected; const char *json; } cases[] = {
        {12000, 0, "{\"formats\":15}"},
        {12002, 1, "{\"formats\":18}"},
        {12003, 0, "{\"formats\":18}"},
        {12006, 1, "{\"formats\":[41,48]}"},
        {12101, 1, "{\"formats\":[41,48]}"},
        {12101, 1, "{\"formats\":{\"min_inclusive\":48,\"max_inclusive\":57}}"},
        {12103, 1, "{\"formats\":{\"min_inclusive\":48,\"max_inclusive\":57}}"},
        {12106, 0, "{\"formats\":81}"},
        {12107, 1, "{\"formats\":81}"},
        {12111, 1, "{\"formats\":[48,94]}"},
        {12109, 1, "{\"min_format\":[88],\"max_format\":[88]}"},
        {12111, 1, "{\"min_format\":[94],\"max_format\":[94]}"},
        {12111, 0, "{\"min_format\":88,\"max_format\":[94,0]}"},
        {12111, -1, "{\"min_format\":[],\"max_format\":[94]}"},
        {12111, -1, "{\"min_format\":[94,0,0],\"max_format\":[94]}"},
        {260100, 0, "{\"min_format\":[107,1],\"max_format\":129}"},
        {260200, 1, "{\"min_format\":[107,1],\"max_format\":129}"},
        {260300, 1, "{\"min_format\":121,\"max_format\":[121,0]}"},
        {260400, 1, "{\"min_format\":[107,1],\"max_format\":129}"},
        {260400, 0, "{\"min_format\":[129,1],\"max_format\":130}"},
        {12106, 1, "{\"formats\":80,\"min_format\":90,\"max_format\":120}"},
        {12109, 0, "{\"formats\":88,\"min_format\":90,\"max_format\":120}"},
        {260400, -1, "{\"min_format\":129}"},
        {260400, -1, "{\"formats\":[130,129]}"},
        {260400, -1, "{\"formats\":[129]}"},
        {260400, -1, "{\"min_format\":[129,-1],\"max_format\":130}"},
        {260400, -1, "{\"min_format\":1.5,\"max_format\":130}"}
    };
    for (size_t i = 0; i < sizeof(cases)/sizeof(*cases); ++i) {
        cJSON *entry = cJSON_Parse(cases[i].json);
        ASSERT_TRUE(ret, entry != NULL);
        ASSERT_EQ(ret, isDataPackOverlayActive(cases[i].release, entry), cases[i].expected);
        cJSON_Delete(entry);
    }
    return ret;
}

int main(void)
{
    int ret = test_probe(0,0) + test_probe(1,0) + test_probe(0,1) + test_ordered_tags() + test_vanilla();
    ret += test_resource_layout();
    ret += test_partial_router();
    ret += test_edges() + test_preset() + test_modern_climate() + test_default_parameters();
    ret += invalid("{}", "array");
    ret += invalid("{\"packs\":[]} trailing", "JSON");
    ret += invalid(PACK(TEMP_NOISE "{\"base_octave\":-10,\"octave_count\":33}"), "noise");
    ret += invalid(PACK(TEMP_NOISE "{\"base_octave\":-5,\"normalize\":\"other\"}"), "noise");
    ret += invalid(PACK(TEMP_NOISE "{\"base_octave\":-1,\"amplitude_modifiers\":[1,2]}"), "noise");
    ret += invalid(PACK(ROUTER "{\"temperature\":{\"type\":\"interval_select\","
        "\"input\":1,\"thresholds\":[1,0],\"functions\":[1,0,1]}}}"), "threshold");
    ret += invalid(PACK(FIXED), "Unknown fixed biome");
    ret += invalid(PACK(SET), "Unknown structure");
    ret += invalid(PACK("\"data/test/worldgen/biome/../steppe.json\":{}"), "path");
    ret += invalid(PACK(ROUTER "{\"temperature\":\"test:loop\"}},"
        "\"data/test/worldgen/density_function/loop.json\":\"test:loop\""), "Circular");
    ret += invalid(PACK(ROUTER "{\"temperature\":{\"type\":\"mod:climate\"}}}"), "Unsupported");
    ret += invalid(PACK(SET "," TAG "{\"values\":[\"#test:frost\"]},"
        COLD "{\"type\":\"jigsaw\",\"biomes\":\"#test:frost\"}"), "Circular");
    return ret != 0;
}
