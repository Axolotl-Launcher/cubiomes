#include "testing.h"
#include "../features/jigsaw.h"
#include "../loot/loot_tables.h"
#include "../loot/items.h"
#include <limits.h>

#define LENGTH(a) (sizeof(a) / sizeof(*(a)))
static Piece pieces[1024];
static JigsawMarker markers[512];

// FNV-1a over the ordered names (including NUL), rotation, origin, and
// inclusive box corners. Encode each number as 4 little-endian bytes so
// this comparison is independent of the host ABI and structure padding.
static uint32_t fingerprint(int mc, int count)
{
    uint32_t h = 2166136261U;
    for (int i = 0; i < count; i++) {
        Piece *p = &pieces[i];
        const char *name = p->name;
        // Pre-1.18 the reference generator hides placed feature IDs.
        if (mc < MC_1_18 && !strncmp(name, "feature/", 8))
            name = "feature";
        do {
            h = (h ^ (uint8_t)*name) * 16777619U;
        } while (*name++);
        int values[] = {p->rot, p->pos.x, p->pos.y, p->pos.z,
                        p->bb0.x, p->bb0.y, p->bb0.z, p->bb1.x, p->bb1.y, p->bb1.z};
        for (size_t k = 0; k < LENGTH(values); k++)
            for (int j = 0; j < 32; j += 8)
                h = (h ^ (uint8_t)((uint32_t)values[k] >> j)) * 16777619U;
    }
    return h;
}

static int test_layouts(void)
{
    int ret = 0;
    // Java Edition's generator invoked directly at these start chunks.
    // Viability is deliberately separate. Includes five abandoned variants.
    static const struct {
        int mc, type, biome;
        int64_t seed;
        int cx, cz, count;
        uint32_t expected;
    } cases[] = {
        {MC_1_14_4, Outpost, -1, 0, 0, 0, 5, 0x4c9b35feU},
        {MC_1_18_2, Outpost, -1, INT64_MAX, 13826, 21525, 17, 0x9c329cffU},
        {MC_1_19_4, Outpost, -1, 1, -10920, 25373, 13, 0xbcf82b04U},
        {MC_1_20_6, Trail_Ruins, -1, 0, 0, 0, 17, 0x0aff28fdU},
        {MC_26_4, Outpost, -1, 0, 0, 0, 14, 0x48ab3bc3U},
        {MC_26_4, Trail_Ruins, -1, 1, -10920, 25373, 21, 0x26943adcU},
        {MC_1_14_4, Village, plains, 12345, 10, 55, 150, 0xa667b5ffU},
        {MC_1_16_1, Bastion, -1, 12345, 12, 20, 48, 0x662462eaU},
        {MC_1_16_5, Bastion, -1, 12345, 12, 20, 171, 0xb40e8b87U},
        {MC_1_18_2, Village, plains, 12345, 10, 55, 183, 0xfdc18e10U},
        {MC_1_19_2, Village, plains, 12345, 10, 55, 107, 0x724d006dU},
        {MC_1_19_2, Ancient_City, -1, 12345, -18, -18, 90, 0xf3963f8aU},
        {MC_1_20_6, Ancient_City, -1, 12345, -18, -18, 90, 0xf3963f8aU},
        {MC_1_21_1, Trial_Chambers, -1, 12345, 0, 14, 292, 0xf21afe29U},
        {MC_1_21_3, Trial_Chambers, -1, 12345, 0, 14, 274, 0xb3ab9ba6U},
        {MC_1_21_11, Village, plains, 35, -2, 3, 147, 0x769bc1c1U},
        {MC_1_21_11, Village, desert, 11, -2, 3, 43, 0xc5d7d131U},
        {MC_1_21_11, Village, savanna, 46, -2, 3, 126, 0x3c59f876U},
        {MC_1_21_11, Village, taiga, 46, -2, 3, 52, 0xdf9dcd6cU},
        {MC_1_21_11, Village, snowy_tundra, 8, -2, 3, 105, 0xd8520446U},
        {MC_26_1, Village, plains, 12345, 10, 55, 107, 0x724d006dU},
        {MC_26_1, Ancient_City, -1, 12345, -18, -18, 90, 0xf3963f8aU},
        {MC_26_1, Trial_Chambers, -1, 12345, 0, 14, 274, 0xb3ab9ba6U},
        {MC_26_1, Bastion, -1, 12345, 12, 20, 172, 0xe40d0869U},
        {MC_26_4, Bastion, -1, -1, -4998, 15679, 81, 0xeaba24fbU},
        {MC_26_4, Bastion, -1, 0, 0, 0, 48, 0xaa805326U},
        {MC_26_4, Bastion, -1, 4696276341823396880, 5428, 16160, 100, 0x77837ee2U},
        {MC_26_4, Village, plains, -1, -4998, 15679, 100, 0x21fe619aU},
        {MC_26_4, Village, desert, 9106067775390533326, 19559, -3415, 103, 0x5f752be2U},
        {MC_26_4, Village, snowy_tundra, -2741745666131832840, -3844, 12466, 126, 0x8cf41455U},
        {MC_26_4, Village, taiga, -6158524397786506287, -13482, 1077, 139, 0xe98f8fb4U},
        {MC_26_4, Village, savanna, 1, 19203, 3607, 127, 0x157f9b82U},
    };
    for (size_t i = 0; i < LENGTH(cases); i++) {
        int mc = cases[i].mc, type = cases[i].type;
        uint64_t seed = cases[i].seed;
        int x = cases[i].cx * 16, z = cases[i].cz * 16;
        StructureSaltConfig salt = {0};
        StructureVariant sv = {0};
        ASSERT_NONZERO(ret, getVariant(&sv, type, mc, seed, x, z, cases[i].biome));
        ASSERT_NONZERO(ret, getStructureSaltConfig(type, mc, sv.biome, &salt));
        if (mc == MC_1_21_11 && type == Village)
            ASSERT_TRUE(ret, sv.abandoned);
        int count = getStructurePieces(pieces, LENGTH(pieces), type, salt,
                type == Bastion || type == Outpost ? NULL : &sv, mc, seed, x, z);
        int before = ret;
        ASSERT_EQ(ret, count, cases[i].count);
        ASSERT_EQ(ret, fingerprint(mc, count), cases[i].expected);
        if (before != ret)
            printf("Layout mismatch at case %zu, chunk (%d, %d)\n", i, cases[i].cx, cases[i].cz);
        for (int j = 0; j < count; j++) {
            Piece *p = &pieces[j];
            ASSERT_TRUE(ret, p->chestCount >= 0 && p->chestCount <= 4);
            for (int k = 0; k < p->chestCount; k++) {
                const LootTableContext *ctx = NULL;
                ASSERT_NONZERO(ret, init_loot_table_name(&ctx, p->lootTables[k], mc));
                ASSERT_TRUE(ret, ctx != NULL);
            }
        }
    }
    return ret;
}

static int generate(int type, int biome, int64_t seed, int cx, int cz, JigsawOptions *opts)
{
    StructureVariant sv = {.biome = biome};
    StructureSaltConfig salt;
    if (!getStructureSaltConfig(type, MC_26_4, biome, &salt))
        return -1;
    return getJigsawPieces(pieces, LENGTH(pieces), type, salt, type == Village ? &sv : NULL,
                           MC_26_4, seed, cx * 16, cz * 16, opts);
}

static int test_outpost_and_excavation(void)
{
    int ret = 0;
    JigsawOptions opts = {.markers = markers, .markerCapacity = LENGTH(markers)};
    ASSERT_EQ(ret, generate(Outpost, -1, 0, 0, 0, &opts), 14);
    ASSERT_EQ(ret, opts.markerCount, 3);
    ASSERT_EQ(ret, markers[0].type, JIGSAW_CHEST);
    ASSERT_EQ(ret, markers[0].pos.x, -9);
    ASSERT_EQ(ret, markers[0].pos.y, 76);
    ASSERT_EQ(ret, markers[0].pos.z, -10);
    ASSERT_TRUE(ret, !isOutpostOvergrown(markers[0].pos));
    ASSERT_EQ(ret, pieces[3].chestCount, 1);
    ASSERT_EQ(ret, pieces[3].lootSeeds[0], UINT64_C(1921444078554437753));
    ASSERT_EQ(ret, markers[1].type, JIGSAW_MOB);
    ASSERT_STR_EQ(ret, markers[1].mob, "iron_golem");
    ASSERT_STR_EQ(ret, markers[2].mob, "allay");
    ASSERT_EQ(ret, markers[2].pieceIndex, 9);

    // This tower's overgrown layer replaces the first chest.
    int64_t seed = INT64_C(2803883233248473555);
    ASSERT_EQ(ret, generate(Outpost, -1, seed, -27724, 19792, &opts), 17);
    ASSERT_NONZERO(ret, isOutpostOvergrown(markers[0].pos));
    ASSERT_EQ(ret, pieces[1].chestCount, 1);
    ASSERT_EQ(ret, pieces[1].lootSeeds[0], UINT64_C(8804272250348254677));
    StructureSaltConfig salt;
    StructureVariant sv = {0};
    ASSERT_NONZERO(ret, getStructureSaltConfig(Outpost, MC_26_4, -1, &salt));
    ASSERT_EQ(ret, getStructurePieces(pieces, 1, Outpost, salt, &sv, MC_26_4,
                                      seed, -27724 * 16, 19792 * 16), 1);
    ASSERT_STR_EQ(ret, pieces[0].name, "pillager_outpost/watchtower");
    pieces[1].depth = -1;
    ASSERT_EQ(ret, getStructurePieces(pieces, 512, Outpost, salt, &sv, MC_26_4,
                                      seed, -27724 * 16, 19792 * 16), 1);
    ASSERT_EQ(ret, pieces[1].depth, -1);
    ASSERT_STR_EQ(ret, pieces[0].name, "pillager_outpost/watchtower");
    ASSERT_EQ(ret, pieces[0].lootSeeds[0], UINT64_C(8804272250348254677));
    ASSERT_EQ(ret, getJigsawPieces(pieces, 1, Outpost, salt, NULL, MC_1_13, 0, 0, 0, NULL), -1);
    ASSERT_EQ(ret, getVariant(&sv, Outpost, MC_1_13, 0, 0, 0, -1), 0);
    ASSERT_NONZERO(ret, getVariant(&sv, Outpost, MC_1_14, 0, 0, 0, -1));
    ASSERT_EQ(ret, getLootTableCountForStructure(Outpost, MC_1_13), 0);
    ASSERT_EQ(ret, getLootTableCountForStructure(Outpost, MC_1_14), 1);

    ASSERT_EQ(ret, generate(Trail_Ruins, -1, 0, 0, 0, &opts), 17);
    ASSERT_EQ(ret, opts.markerCount, 90);
    int rare = 0;
    for (int i = 0; i < opts.markerCount; i++) {
        JigsawMarker m = markers[i];
        ASSERT_EQ(ret, m.type, JIGSAW_SUSPICIOUS_GRAVEL);
        ASSERT_EQ(ret, m.chestIndex, -1);
        ASSERT_EQ(ret, pieces[m.pieceIndex].chestCount, 0);
        if (!strcmp(m.lootTable, "archaeology/trail_ruins_rare"))
            rare++;
        else
            ASSERT_STR_EQ(ret, m.lootTable, "archaeology/trail_ruins_common");
        for (int j = 0; j < i; j++)
            ASSERT_TRUE(ret, m.pos.x != markers[j].pos.x || m.pos.y != markers[j].pos.y ||
                             m.pos.z != markers[j].pos.z);
    }
    ASSERT_EQ(ret, rare, 24);
    ASSERT_EQ(ret, markers[6].pos.x, -5);
    ASSERT_EQ(ret, markers[6].pos.y, 49);
    ASSERT_EQ(ret, markers[6].pos.z, -3);
    ASSERT_STR_EQ(ret, markers[6].lootTable, "archaeology/trail_ruins_rare");
    ASSERT_EQ(ret, getTrailRuinsLootSeed(markers[6].pos), (uint64_t)-INT64_C(8847327907545819272));
    opts.markerCapacity = 1;
    markers[1].type = -1;
    ASSERT_EQ(ret, generate(Trail_Ruins, -1, 0, 0, 0, &opts), 17);
    ASSERT_EQ(ret, opts.markerCount, 90);
    ASSERT_EQ(ret, markers[1].type, -1);
    ASSERT_EQ(ret, getJigsawPieces(pieces, 1, Trail_Ruins, salt, NULL, MC_1_19_4, 0, 0, 0, NULL), -1);
    return ret;
}

static int test_markers(void)
{
    int ret = 0;
    JigsawOptions opts = {.markers = markers, .markerCapacity = LENGTH(markers)};
    ASSERT_EQ(ret, generate(Village, taiga, -6158524397786506287, -13482, 1077, &opts), 139);
    // Only two of the six weaponsmith buildings have a loot chest.
    ASSERT_EQ(ret, opts.professions[JIGSAW_WEAPONSMITH], 6);
    int smiths = 0;
    for (int i = 0; i < opts.markerCount; i++)
        smiths += !strcmp(markers[i].lootTable, "chests/village/village_weaponsmith");
    ASSERT_EQ(ret, smiths, 2);
    ASSERT_EQ(ret, pieces[40].type, JIGSAW_WEAPONSMITH);
    ASSERT_EQ(ret, pieces[40].lootSeeds[0], 1839270267581271912ULL);
    ASSERT_EQ(ret, generate(Village, savanna, 7782386589271531000, 9035, -6961, &opts), 79);
    ASSERT_EQ(ret, opts.professions[JIGSAW_WEAPONSMITH], 3);
    ASSERT_EQ(ret, opts.professions[JIGSAW_TOOLSMITH], 1);

    // The sauna has five joints and three table-backed chests.
    ASSERT_EQ(ret, generate(Ancient_City, -1, 2, 0, 0, &opts), 75);
    ASSERT_STR_EQ(ret, pieces[25].name, "ancient_city/structures/sauna_1");
    ASSERT_EQ(ret, pieces[25].chestCount, 3);
    int sauna = 0;
    for (int i = 0; i < opts.markerCount; i++) {
        if (markers[i].pieceIndex == 25)
            ASSERT_EQ(ret, markers[i].chestIndex, sauna++);
    }
    ASSERT_EQ(ret, sauna, 3);

    ASSERT_EQ(ret, generate(Ancient_City, -1, 12345, -18, -18, &opts), 90);
    ASSERT_EQ(ret, opts.professions[JIGSAW_WEAPONSMITH], 0);
    ASSERT_EQ(ret, opts.markerCount, 19);
    ASSERT_EQ(ret, markers[0].chestIndex, -1);
    ASSERT_EQ(ret, markers[0].itemCount, 1);
    if (markers[0].items) {
        ASSERT_STR_EQ(ret, markers[0].items[0].name, "golden_apple");
        ASSERT_EQ(ret, markers[0].items[0].slot, 13);
    } else {
        ASSERT_TRUE(ret, markers[0].items != NULL);
    }
    ASSERT_EQ(ret, markers[1].pos.x, -238);
    ASSERT_EQ(ret, markers[1].pos.y, -47);
    ASSERT_EQ(ret, markers[1].pos.z, -298);
    ASSERT_EQ(ret, markers[1].pieceIndex, 16);
    ASSERT_EQ(ret, pieces[16].chestCount, 2);
    ASSERT_EQ(ret, pieces[16].lootSeeds[0], 627518520915751365ULL);
    ASSERT_EQ(ret, pieces[16].lootSeeds[1], 7076151822659705826ULL);

    ASSERT_EQ(ret, generate(Trial_Chambers, -1, 12345, 0, 14, &opts), 274);
    ASSERT_EQ(ret, opts.markerCount, 139);
    int counts[JIGSAW_SPAWNER + 1] = {0};
    for (int i = 0; i < opts.markerCount; i++) {
        JigsawMarker m = markers[i];
        counts[m.type]++;
        if (m.type == JIGSAW_TRIAL_SPAWNER) {
            ASSERT_TRUE(ret, m.mob != NULL);
            if (m.pieceIndex == 175)
                ASSERT_STR_EQ(ret, m.mob, "bogged");
        }
        if (m.chestIndex >= 0) {
            Piece *p = &pieces[m.pieceIndex];
            ASSERT_TRUE(ret, m.chestIndex < p->chestCount);
            ASSERT_EQ(ret, m.pos.x, p->chestPoses[m.chestIndex].x);
            ASSERT_EQ(ret, m.pos.z, p->chestPoses[m.chestIndex].z);
            ASSERT_STR_EQ(ret, m.lootTable, p->lootTables[m.chestIndex]);
            ASSERT_TRUE(ret, !isJigsawLootSeedEstimated(p, m.chestIndex));
        }
    }
    ASSERT_EQ(ret, counts[JIGSAW_TRIAL_SPAWNER], 19);
    ASSERT_EQ(ret, counts[JIGSAW_VAULT], 32);
    ASSERT_EQ(ret, counts[JIGSAW_OMINOUS_VAULT], 7);
    ASSERT_EQ(ret, counts[JIGSAW_DECORATED_POT], 54);
    ASSERT_EQ(ret, counts[JIGSAW_DISPENSER], 6);
    ASSERT_EQ(ret, markers[0].pos.y, -24);
    ASSERT_EQ(ret, markers[0].chestIndex, -1);
    ASSERT_STR_EQ(ret, markers[0].lootTable, "chests/trial_chambers/reward_ominous");
    ASSERT_EQ(ret, pieces[8].lootSeeds[0], 6279151149649992540ULL);
    ASSERT_EQ(ret, pieces[27].lootSeeds[1], (uint64_t)-8039576095522653224LL);

    ASSERT_EQ(ret, generate(Bastion, -1, 12345, 12, 20, &opts), 172);
    ASSERT_EQ(ret, opts.markerCount, 6);
    ASSERT_EQ(ret, markers[0].type, JIGSAW_SPAWNER);
    ASSERT_STR_EQ(ret, markers[0].mob, "magma_cube");
    ASSERT_STR_EQ(ret, markers[1].lootTable, "chests/bastion_treasure");
    ASSERT_EQ(ret, pieces[4].lootSeeds[0], (uint64_t)-3792483913964000151LL);
    ASSERT_EQ(ret, pieces[13].lootSeeds[1], (uint64_t)-7114907142507457912LL);
    return ret;
}

static int flat(void *data, int x, int z)
{
    (void)x;
    (void)z;
    return *(int *)data;
}

static int advance(void *data, const Piece *feature, RandomSource *rnd)
{
    (void)data;
    (void)feature;
    absNextLong(rnd);
    return 1;
}

static int test_start_point(void)
{
    int ret = 0;
    Pos3 center;
    ASSERT_NONZERO(ret, getJigsawStart(&center, Trail_Ruins, NULL, MC_26_4, 12345, 608, 32, NULL));
    ASSERT_EQ(ret, center.x, 610);
    ASSERT_EQ(ret, center.y, 79);
    ASSERT_EQ(ret, center.z, 30);
    // Repeated queries can share noise, but switching worlds must invalidate it.
    JigsawOptions large = {.flags = LARGE_BIOMES};
    ASSERT_NONZERO(ret, getJigsawStart(&center, Trail_Ruins, NULL, MC_26_4, 12345, 608, 32, &large));
    ASSERT_EQ(ret, center.y, 48);
    ASSERT_NONZERO(ret, getJigsawStart(&center, Trail_Ruins, NULL, MC_26_4, 12345, 608, 32, NULL));
    ASSERT_EQ(ret, center.y, 79);
    ASSERT_NONZERO(ret, getJigsawStart(&center, Trail_Ruins, NULL, MC_26_4, 1, 608, 32, NULL));
    ASSERT_EQ(ret, center.y, 48);
    ASSERT_NONZERO(ret, getJigsawStart(&center, Outpost, NULL, MC_1_17, 12345, 608, 32, NULL));
    ASSERT_EQ(ret, center.y, 63);
    ASSERT_NONZERO(ret, getJigsawStart(&center, Trail_Ruins, NULL, MC_26_4, 12345, 608, 32, NULL));
    ASSERT_EQ(ret, center.y, 79);
    int y = 72;
    JigsawOptions opts = {.height = flat, .data = &y};
    ASSERT_NONZERO(ret, getJigsawStart(&center, Trail_Ruins, NULL, MC_26_4, 12345, -6768, -2576, &opts));
    ASSERT_EQ(ret, center.x, -6765);
    ASSERT_EQ(ret, center.y, 57);
    ASSERT_EQ(ret, center.z, -2573);
    y = INT_MIN;
    ASSERT_EQ(ret, getJigsawStart(&center, Trail_Ruins, NULL, MC_26_4, 12345, 608, 32, &opts), 0);
    ASSERT_EQ(ret, getJigsawStart(&center, Trail_Ruins, NULL, MC_1_19_4, 0, 0, 0, NULL), 0);
    ASSERT_EQ(ret, getJigsawStart(NULL, Trail_Ruins, NULL, MC_26_4, 12345, 608, 32, NULL), 0);
    ASSERT_EQ(ret, getJigsawStart(&center, Village, NULL, MC_26_4, 0, 0, 0, NULL), 0);
    return ret;
}

static int test_options(void)
{
    int ret = 0;
    JigsawOptions opts = {.flags = LARGE_BIOMES};
    int n = generate(Village, plains, 0, 0, 0, &opts);
    ASSERT_EQ(ret, n, 108);
    ASSERT_EQ(ret, fingerprint(MC_26_4, n), 0xf035f9e9U);
    opts.flags = 0;
    ASSERT_POSITIVE(ret, generate(Village, snowy_tundra, 0, 0, 0, &opts));
    ASSERT_EQ(ret, opts.markerCount, 5);
    ASSERT_TRUE(ret, !isJigsawLootSeedEstimated(&pieces[77], 0));
    // A preceding snow pile in this chunk can consume decoration random values.
    ASSERT_TRUE(ret, isJigsawLootSeedEstimated(&pieces[78], 0));
    uint64_t estimate = pieces[78].lootSeeds[0];
    opts.advanceFeature = advance;
    ASSERT_POSITIVE(ret, generate(Village, snowy_tundra, 0, 0, 0, &opts));
    ASSERT_TRUE(ret, !isJigsawLootSeedEstimated(&pieces[78], 0));
    ASSERT_NEQ(ret, pieces[78].lootSeeds[0], estimate);
    int y = 72;
    opts = (JigsawOptions){.height = flat, .data = &y};
    ASSERT_POSITIVE(ret, generate(Village, meadow, 42, -2, 3, &opts));
    ASSERT_EQ(ret, pieces[0].pos.y, 71);
    y = INT_MIN;
    ASSERT_EQ(ret, generate(Village, meadow, 42, -2, 3, &opts), -1);

    StructureSaltConfig salt;
    ASSERT_NONZERO(ret, getStructureSaltConfig(Bastion, MC_26_4, -1, &salt));
    StructureVariant sv;
    ASSERT_NONZERO(ret, getVariant(&sv, Bastion, MC_26_4, 12345, 192, 320, -1));
    // A variant selects the guaranteed chest piece regardless of the shared limit.
    ASSERT_EQ(ret, getStructurePieces(pieces, 1, Bastion, salt, &sv, MC_26_4, 12345, 192, 320), 1);
    ASSERT_EQ(ret, pieces[0].chestCount, 2);
    ASSERT_STR_EQ(ret, pieces[0].name, "bastion/treasure/ramparts/mid_wall_main");
    pieces[1].depth = -1;
    uint64_t first = pieces[0].lootSeeds[0];
    ASSERT_EQ(ret, getStructurePieces(pieces, 512, Bastion, salt, &sv, MC_26_4, 12345, 192, 320), 1);
    ASSERT_EQ(ret, pieces[0].lootSeeds[0], first);
    ASSERT_EQ(ret, pieces[1].depth, -1);
    ASSERT_EQ(ret, getJigsawPieces(pieces, 1, Bastion, salt, &sv, MC_26_4, 12345, 192, 320, &opts), 1);
    ASSERT_EQ(ret, opts.truncated, 1);
    ASSERT_EQ(ret, pieces[1].depth, -1);
    ASSERT_STR_EQ(ret, pieces[0].name, "bastion/treasure/big_air_full");
    markers[1].pieceIndex = -1;
    opts = (JigsawOptions){.markers = markers, .markerCapacity = 1};
    ASSERT_EQ(ret, getJigsawPieces(pieces, 172, Bastion, salt, &sv, MC_26_4, 12345, 199, 327, &opts), 172);
    ASSERT_EQ(ret, opts.truncated, 0);
    ASSERT_EQ(ret, opts.markerCount, 6);
    ASSERT_EQ(ret, markers[1].pieceIndex, -1);
    ASSERT_EQ(ret, getJigsawPieces(NULL, 1, Bastion, salt, NULL, MC_26_4, 0, 0, 0, &opts), -1);
    ASSERT_EQ(ret, opts.markerCount, 0);
    ASSERT_EQ(ret, getJigsawPieces(pieces, 0, Bastion, salt, NULL, MC_26_4, 0, 0, 0, NULL), -1);
    ASSERT_EQ(ret, getJigsawPieces(pieces, 1, Village, salt, NULL, MC_26_4, 0, 0, 0, NULL), -1);
    ASSERT_EQ(ret, getJigsawPieces(pieces, 1, Trial_Chambers, salt, NULL, MC_1_20, 0, 0, 0, NULL), -1);
    ASSERT_TRUE(ret, !getStructureSaltConfig(Village, MC_1_13, plains, &salt));
    ASSERT_TRUE(ret, !getStructureSaltConfig(Village, MC_26_4, ocean, &salt));
    ASSERT_TRUE(ret, !getStructureSaltConfig(Bastion, MC_1_15, -1, &salt));
    ASSERT_TRUE(ret, !getStructureSaltConfig(Ancient_City, MC_1_18, -1, &salt));
    ASSERT_TRUE(ret, !getStructureSaltConfig(Trial_Chambers, MC_1_20, -1, &salt));
    return ret;
}

static int test_salts(void)
{
    int ret = 0;
    // Decoration order changes independently of template and loot data.
    static const struct {
        int mc, type, biome, step, index;
    } cases[] = {
        {MC_1_14, Village, plains, 3, 9},
        {MC_1_16_1, Village, taiga, 4, 11},
        {MC_1_16_1, Bastion, -1, 4, 12},
        {MC_1_18, Village, desert, 4, 14},
        {MC_1_19_2, Village, plains, 4, 14},
        {MC_1_19_2, Bastion, -1, 4, 13},
        {MC_1_19_2, Ancient_City, -1, 7, 2},
        {MC_1_19_4, Ancient_City, -1, 7, 0},
        {MC_1_20, Trail_Ruins, -1, 3, 3},
        {MC_1_21_1, Trial_Chambers, -1, 3, 4},
        {MC_26_2, Bastion, -1, 4, 0},
        {MC_26_2, Village, desert, 4, 21},
        {MC_26_3, Village, meadow, 4, 40},
        {MC_26_3, Bastion, -1, 4, 18},
        {MC_26_4, Village, snowy_tundra, 4, 42},
    };
    for (size_t i = 0; i < LENGTH(cases); i++) {
        StructureSaltConfig salt = {0};
        ASSERT_NONZERO(ret, getStructureSaltConfig(cases[i].type, cases[i].mc, cases[i].biome, &salt));
        ASSERT_EQ(ret, salt.generationStep, cases[i].step);
        ASSERT_EQ(ret, salt.decoratorIndex, cases[i].index);
    }
    return ret;
}

int main(void)
{
    int ret = test_layouts();
    ret += test_salts();
    ret += test_outpost_and_excavation();
    ret += test_markers();
    ret += test_start_point();
    ret += test_options();
    return ret != 0;
}
