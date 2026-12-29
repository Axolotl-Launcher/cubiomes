#include "testing.h"
#include "../features/mansion.h"

#define LENGTH(a) (sizeof(a) / sizeof(*(a)))
static Piece pieces[1024];
static JigsawMarker markers[256];

// Ordered Java generator fixtures. Include the mirror before position and
// bounds. The first two older fixtures cover only template transformations.
static uint32_t fingerprint(int n, int bounds)
{
    uint32_t h = 2166136261U;
    for (int i = 0; i < n; i++) {
        Piece *p = pieces + i;
        const char *s = p->name;
        do {
            h = (h ^ (uint8_t)*s) * 16777619U;
        } while (*s++);
        int fields[] = {p->rot, getMansionMirror(p), p->pos.x, p->pos.y, p->pos.z,
            p->bb0.x, p->bb0.y, p->bb0.z, p->bb1.x, p->bb1.y, p->bb1.z};
        for (int j = 0; j < (bounds ? 11 : 5); j++)
            for (int k = 0; k < 32; k += 8)
                h = (h ^ (uint8_t)((uint32_t)fields[j] >> k)) * 16777619U;
    }
    return h;
}

static int flat(void *data, int x, int z)
{
    (void)x;
    (void)z;
    return *(const int *)data;
}

static int test_layout(void)
{
    int ret = 0;
    static const struct {
        int mc;
        int64_t seed;
        int cx, cz, n, height;
        uint32_t hash;
    } cases[] = {
        {MC_1_11, 0, 0, 0, 590, 80, 0xd19927d7U},
        {MC_1_13, 0, 0, 0, 590, 80, 0x07f51f98U},
        {MC_1_14, 0, 0, 0, 590, 81, 0x818ead28U},
        {MC_1_18, 0, 0, 0, 590, 0, 0x848f2262U},
        {MC_1_19_2, 0, 0, 0, 590, 0, 0xa159c9c7U},
        {MC_1_21_5, 0, 0, 0, 590, 0, 0xa159c9c7U},
        {MC_1_21_6, 0, 0, 0, 590, 0, 0x6a56034dU},
        {MC_26_4, -1, 24218, -6726, 578, 0, 0x664846bcU},
        {MC_26_4, INT64_MIN, 11950, -20107, 559, 0, 0x17653c3fU},
        {MC_26_4, INT64_C(484059988895880633), 17822, -21586, 572, 0, 0xd3aaa7cfU}
    };
    for (size_t i = 0; i < LENGTH(cases); i++) {
        int mc = cases[i].mc, x = cases[i].cx * 16, z = cases[i].cz * 16;
        uint64_t seed = cases[i].seed;
        int height = cases[i].height;
        StructureSaltConfig salt = {0};
        StructureVariant sv;
        ASSERT_NONZERO(ret, getVariant(&sv, Mansion, mc, seed, x, z, -1));
        ASSERT_EQ(ret, getStructureSaltConfig(Mansion, mc, -1, &salt), mc >= MC_1_13);
        if (mc >= MC_1_13) {
            ASSERT_EQ(ret, salt.generationStep, mc < MC_1_16_1 ? 3 : 4);
            ASSERT_EQ(ret, salt.decoratorIndex, mc < MC_1_16_1 ? 7 :
                    mc < MC_1_19_4 ? 1 : mc < MC_26_3 ? 5 : 23);
        }
        JigsawOptions opts = {.height = flat, .data = &height};
        int n = height ? getMansionPieces(pieces, LENGTH(pieces), salt, mc, seed, x, z, &opts)
                       : getStructurePieces(pieces, LENGTH(pieces), Mansion, salt, &sv, mc, seed, x, z);
        ASSERT_EQ(ret, n, cases[i].n);
        ASSERT_EQ(ret, fingerprint(n, mc >= MC_1_14), cases[i].hash);
        ASSERT_EQ(ret, pieces[0].rot, sv.rotation);
        for (int j = 0; j < n; j++) {
            ASSERT_TRUE(ret, pieces[j].depth >= 0 && pieces[j].depth < 3);
            ASSERT_TRUE(ret, pieces[j].chestCount <= (mc < MC_1_13 ? 0 : 2));
        }
    }
    return ret;
}

static int test_markers(void)
{
    int ret = 0;
    StructureSaltConfig salt;
    ASSERT_NONZERO(ret, getStructureSaltConfig(Mansion, MC_26_4, -1, &salt));
    ASSERT_EQ(ret, salt.generationStep, 4);
    ASSERT_EQ(ret, salt.decoratorIndex, 23);
    JigsawOptions opts = {.markers = markers, .markerCapacity = LENGTH(markers)};
    ASSERT_EQ(ret, getMansionPieces(pieces, 590, salt, MC_26_4, 0, 15, 1, &opts), 590);
    ASSERT_TRUE(ret, !opts.truncated);
    ASSERT_EQ(ret, opts.markerCount, 35);
    ASSERT_EQ(ret, pieces[561].type, MANSION_SECRET);
    ASSERT_EQ(ret, pieces[561].depth, 2);
    ASSERT_EQ(ret, pieces[561].chestCount, 2);
    ASSERT_EQ(ret, pieces[561].chestPoses[0].x, 42);
    ASSERT_EQ(ret, pieces[561].chestPoses[1].x, 54);
    ASSERT_EQ(ret, pieces[561].lootSeeds[0], (uint64_t)-INT64_C(5110705599431273761));
    ASSERT_EQ(ret, pieces[561].lootSeeds[1], UINT64_C(8108932578070881287));
    ASSERT_EQ(ret, getMansionMirror(pieces + 364), MANSION_FRONT_BACK);
    int axe = 0, allays = 0;
    for (int i = 0; i < opts.markerCount; i++) {
        JigsawMarker *a = markers + i;
        Piece *p = pieces + a->pieceIndex;
        ASSERT_TRUE(ret, a->pos.x >= p->bb0.x && a->pos.x <= p->bb1.x);
        ASSERT_TRUE(ret, a->pos.y >= p->bb0.y && a->pos.y <= p->bb1.y);
        ASSERT_TRUE(ret, a->pos.z >= p->bb0.z && a->pos.z <= p->bb1.z);
        if (a->mob && !strcmp(a->mob, "allay"))
            allays++;
        if (a->pieceIndex == 364) {
            axe++;
            ASSERT_EQ(ret, a->pos.x, 65);
            ASSERT_EQ(ret, a->pos.y, 63);
            ASSERT_EQ(ret, a->pos.z, -29);
            ASSERT_EQ(ret, a->chestIndex, -1);
            ASSERT_EQ(ret, a->itemCount, 1);
            ASSERT_STR_EQ(ret, a->items[0].name, "iron_axe");
            ASSERT_EQ(ret, a->items[0].slot, 10);
            int level = 0;
            ASSERT_STR_EQ(ret, getMansionEnchantment(a->items, &level), "efficiency");
            ASSERT_EQ(ret, level, 1);
        }
    }
    ASSERT_EQ(ret, axe, 1);
    ASSERT_EQ(ret, allays, 8);
    ASSERT_EQ(ret, getMansionPieces(pieces, 1024, salt, MC_26_4,
            -INT64_C(528749838235636514), 29049*16, -10998*16, &opts), 556);
    int trapped = 0;
    for (int i = 0; i < opts.markerCount; i++) {
        if (markers[i].type != JIGSAW_TRAPPED_CHEST)
            continue;
        trapped++;
        ASSERT_EQ(ret, markers[i].itemCount, 2);
        ASSERT_STR_EQ(ret, markers[i].items->name, "ender_pearl");
    }
    ASSERT_EQ(ret, trapped, 1);
    int spawners = 0;
    salt = (StructureSaltConfig){0};
    ASSERT_EQ(ret, getMansionPieces(pieces, 1024, salt, MC_1_11, 25, 0, 0, &opts), 592);
    for (int i = 0; i < opts.markerCount; i++) {
        if (markers[i].type != JIGSAW_SPAWNER)
            continue;
        spawners++;
        ASSERT_EQ(ret, markers[i].pieceIndex, 573);
        ASSERT_STR_EQ(ret, markers[i].mob, "spider");
    }
    ASSERT_EQ(ret, spawners, 1);
    return ret;
}

static int test_limits(void)
{
    int ret = 0;
    StructureSaltConfig salt = {4, 23};
    JigsawOptions opts = {.markers = markers, .markerCapacity = 1};
    markers[1].type = -1;
    ASSERT_EQ(ret, getMansionPieces(pieces, 589, salt, MC_26_4, 0, 0, 0, &opts), 589);
    ASSERT_TRUE(ret, opts.truncated);
    ASSERT_EQ(ret, opts.markerCount, 35);
    ASSERT_EQ(ret, markers[1].type, -1);
    ASSERT_EQ(ret, getMansionPieces(pieces, 1, salt, MC_1_10, 0, 0, 0, &opts), -1);
    ASSERT_EQ(ret, getLootTableCountForStructure(Mansion, MC_1_10), 0);
    ASSERT_EQ(ret, getLootTableCountForStructure(Mansion, MC_1_11), 1);
    ASSERT_EQ(ret, opts.markerCount, 0);
    ASSERT_TRUE(ret, !opts.truncated);
    ASSERT_EQ(ret, getMansionPieces(pieces, 0, salt, MC_26_4, 0, 0, 0, NULL), -1);
    int height = 321;
    opts.height = flat;
    opts.data = &height;
    ASSERT_EQ(ret, getMansionPieces(pieces, 1, salt, MC_26_4, 0, 0, 0, &opts), -1);
    Generator g;
    setupGenerator(&g, MC_26_4, 0);
    applySeed(&g, DIM_OVERWORLD, 0);
    ASSERT_TRUE(ret, isViableStructureTerrain(Mansion, &g, 0, 0));
    applySeed(&g, DIM_OVERWORLD, -INT64_C(4261479296925732020));
    ASSERT_TRUE(ret, !isViableStructureTerrain(Mansion, &g, 13143*16, -11154*16));
    return ret;
}

int main(void)
{
    int failures = test_layout();
    failures += test_markers();
    failures += test_limits();
    return failures != 0;
}
