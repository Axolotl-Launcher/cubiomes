#include "testing.h"
#include "../finders.h"

static int test_structures_1_16_5() {
    int ret = 0;

    int mc = MC_1_16_5;

    StructureConfig sconf;
    int posX, posZ;
    Pos out;

    ASSERT_NONZERO(ret, getStructureConfig(Ruined_Portal_N, mc, &sconf));
    ASSERT_EQ(ret, sconf.regionSize, 25);
    ASSERT_EQ(ret, sconf.chunkRange, 15);
    ASSERT_EQ(ret, sconf.salt, 34222645);

    posX = 528, posZ = 160;
    getStructurePos(Ruined_Portal_N, mc, 1551515151585454ULL, floordiv(posX >> 4, sconf.regionSize), floordiv(posZ >> 4, sconf.regionSize), &out);
    ASSERT_EQ(ret, posX, out.x);
    ASSERT_EQ(ret, posZ, out.z);

    ASSERT_NONZERO(ret, getStructureConfig(Fortress, mc, &sconf));
    ASSERT_EQ(ret, sconf.regionSize, 27);
    ASSERT_EQ(ret, sconf.chunkRange, 27 - 4);
    ASSERT_EQ(ret, sconf.salt, 30084232);

    posX = 544, posZ = 32;
    getStructurePos(Fortress, mc, 1551515151585454ULL, floordiv(posX >> 4, sconf.regionSize), floordiv(posZ >> 4, sconf.regionSize), &out);
    ASSERT_EQ(ret, posX, out.x);
    ASSERT_EQ(ret, posZ, out.z);

    return ret;
}

static int test_end_city_height_versions() {
    int ret = 0;
    uint64_t seed = 6983438112510666596ULL;
    int versions[] = {MC_1_9, MC_1_10, MC_1_11, MC_1_12, MC_1_13, MC_1_14, MC_1_18, MC_1_19, MC_26_3};
    int numVersions = sizeof(versions) / sizeof(*versions);
    for (int i = 0; i < numVersions; i++) {
        SurfaceNoise sn;
        initSurfaceNoise(&sn, DIM_END, seed, versions[i]);
        Generator g;
        setupGenerator(&g, versions[i], 0);
        applySeed(&g, DIM_END, seed);
        Pos pos;
        ASSERT_NONZERO(ret, getStructurePos(End_City, g.mc, seed, -40, -17, &pos));
        ASSERT_EQ(ret, pos.x, -12768);
        ASSERT_EQ(ret, pos.z, -5424);
        ASSERT_NONZERO(ret, isViableStructurePos(End_City, &g, pos.x, pos.z, 0));
        int expectedHeight = g.mc <= MC_1_12 ? 60 : 0;
        ASSERT_EQ(ret, isViableEndCityTerrain(&g, &sn, pos.x, pos.z), expectedHeight);
        ASSERT_EQ(ret, isViableEndCityTerrain(&g, &sn, -12760, -5416), expectedHeight);
    }
    return ret;
}

// Java 26.4 Structure.generate with the registered trail ruins biome set.
// Each row is a real random_spread candidate. Some towers cross a biome
// boundary horizontally, others land in a cave under a valid surface biome.
static int test_trail_ruins_starts(void)
{
    int ret = 0;
    const struct {
        uint64_t seed;
        int flags, x, z, accepted;
    } cases[] = {
        {12345, 0, 608, 32, 0},
        {12345, 0, 1328, 336, 1},
        {12345, 0, -6768, -2576, 1},
        {12345, 0, 608, -4864, 1},
        {12345, 0, -4336, 7872, 0},
        {UINT64_MAX, 0, -3664, -3200, 1},
        {UINT64_MAX, 0, 4512, 5136, 0},
        {12345, LARGE_BIOMES, 2736, -7440, 1},
        {12345, LARGE_BIOMES, 4368, -2688, 0},
        {12345, LARGE_BIOMES, 1328, 336, 0},
    };
    Generator g;
    for (size_t i = 0; i < sizeof(cases)/sizeof(*cases); i++) {
        setupGenerator(&g, MC_26_4, cases[i].flags);
        applySeed(&g, DIM_OVERWORLD, cases[i].seed);
        int x = cases[i].x, z = cases[i].z;
        ASSERT_EQ(ret, isViableStructurePos(Trail_Ruins, &g, x, z, 0), cases[i].accepted);
        ASSERT_EQ(ret, isViableStructurePos(Trail_Ruins, &g, x+15, z+15, 0), cases[i].accepted);
    }
    setupGenerator(&g, MC_1_19_4, 0);
    applySeed(&g, DIM_OVERWORLD, 12345);
    ASSERT_EQ(ret, isViableStructurePos(Trail_Ruins, &g, 1328, 336, 0), 0);
    return ret;
}

int main() {
    int ret = 0;

    ret += test_trail_ruins_starts();
    ret += test_structures_1_16_5();
    ret += test_end_city_height_versions();

    return ret;
}
