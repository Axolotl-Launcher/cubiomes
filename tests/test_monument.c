#include "testing.h"
#include "../features/monument.h"

#include <stdlib.h>

#define LENGTH(a) (sizeof(a) / sizeof(*(a)))
static Piece pieces[MONUMENT_MAX_PIECES];
static MonumentLayout layout;

static uint32_t hash(uint32_t h, int value)
{
    return (h ^ (uint32_t)value) * 16777619U;
}

// Java room graph followed by the ordered children of the main building.
static uint32_t rooms(int n)
{
    uint32_t h = hash(2166136261U, pieces->rot);
    for (int i = 0; i < MONUMENT_GRID_SIZE; i++)
        h = hash(h, layout.cells[i].openings);
    for (int i = 1; i < n; i++) {
        Piece *p = pieces + i;
        int fields[] = {p->type, p->additionalData, layout.rooms[i].cell,
            p->bb0.x, p->bb0.y, p->bb0.z, p->bb1.x, p->bb1.y, p->bb1.z};
        for (size_t j = 0; j < LENGTH(fields); j++)
            h = hash(h, fields[j]);
    }
    return h;
}

static int compare(const void *a, const void *b)
{
    const Pos3 *p = a, *q = b;
    if (p->x != q->x) return p->x - q->x;
    if (p->y != q->y) return p->y - q->y;
    return p->z - q->z;
}

// Hash sponge coordinates in world XYZ order, including chunk seams.
static uint32_t sponges(int n)
{
    Pos3 blocks[MONUMENT_MAX_PIECES * 72];
    int count = 0;
    for (int i = 1; i < n; i++)
        for (int y = 0; y < 2; y++)
            for (int k = 0; k < 36; k++)
                if ((layout.rooms[i].sponges[y] >> k) & 1)
                    blocks[count++] = getMonumentPosition(pieces + i, 1 + k%6, y+2, 1 + k/6);
    qsort(blocks, count, sizeof(*blocks), compare);
    uint32_t h = 2166136261U;
    for (int i = 0; i < count; i++) {
        h = hash(h, blocks[i].x);
        h = hash(h, blocks[i].y);
        h = hash(h, blocks[i].z);
    }
    return h;
}

static int test_rooms(void)
{
    int ret = 0;
    static const struct {
        int mc;
        int64_t seed;
        int x, z, rotation, n;
        uint32_t graph;
        int count;
        uint32_t spongeHash;
    } cases[] = {
        {MC_1_8, 0, 0, 0, 2, 32, 0xbe1090cbU, -1, 0},
        {MC_1_14, 0, 0, 0, 2, 32, 0x33205a6bU, -1, 0},
        {MC_26_4, 0, 0, 0, 2, 32, 0x33205a6bU, 56, 0x6ed67212U},
        {MC_26_4, -1, 24218, -6726, 1, 32, 0xcd3a7985U, 54, 0xe20217caU},
        {MC_26_4, INT64_MIN, 11950, -20107, 3, 32, 0x897a3b14U, 38, 0xfbf512e6U},
        {MC_26_4, INT64_C(484059988895880633), 17822, -21586, 0, 31, 0x6d0ff19bU, 155, 0x02582bd2U},
        {MC_26_4, -INT64_C(528749838235636514), 29049, -10998, 3, 28, 0xe356e1e9U, 0, 0x811c9dc5U}
    };
    for (size_t k = 0; k < LENGTH(cases); k++) {
        int mc = cases[k].mc, x = 16*cases[k].x, z = 16*cases[k].z;
        uint64_t seed = cases[k].seed;
        StructureSaltConfig salt = {0};
        StructureVariant sv;
        ASSERT_EQ(ret, getStructureSaltConfig(Monument, mc, -1, &salt), mc >= MC_1_13);
        ASSERT_NONZERO(ret, getVariant(&sv, Monument, mc, seed, x, z, -1));
        ASSERT_EQ(ret, sv.rotation, cases[k].rotation);
        int n = getMonumentPieces(pieces, MONUMENT_MAX_PIECES, salt, mc, seed, x+7, z+3, &layout);
        ASSERT_EQ(ret, n, cases[k].n);
        ASSERT_TRUE(ret, !layout.truncated);
        ASSERT_EQ(ret, layout.decorated, mc >= MC_1_13);
        ASSERT_EQ(ret, rooms(n), cases[k].graph);
        ASSERT_EQ(ret, pieces->bb0.x, x + sv.x);
        ASSERT_EQ(ret, pieces->bb0.z, z + sv.z);
        ASSERT_EQ(ret, pieces->bb0.y, sv.y);
        ASSERT_EQ(ret, pieces->bb1.y, sv.y + sv.sy - 1);
        ASSERT_EQ(ret, pieces[1].type, MONUMENT_ENTRY);
        ASSERT_EQ(ret, pieces[2].type, MONUMENT_CORE);
        ASSERT_EQ(ret, pieces[n-1].type, MONUMENT_PENTHOUSE);
        ASSERT_EQ(ret, pieces[n-2].additionalData ^ pieces[n-3].additionalData, 1);
        if (cases[k].count >= 0) {
            ASSERT_EQ(ret, layout.spongeCount, cases[k].count);
            ASSERT_EQ(ret, sponges(n), cases[k].spongeHash);
        }
        ASSERT_EQ(ret, getStructurePieces(pieces, n, Monument, salt, NULL, mc, seed, x, z), n);
        ASSERT_EQ(ret, rooms(n), cases[k].graph);
    }
    return ret;
}

static int test_limits(void)
{
    int ret = 0;
    StructureSaltConfig salt = {4, 24};
    ASSERT_EQ(ret, getMonumentPieces(pieces, 32, salt, MC_26_4, 0, 0, 0, &layout), 32);
    ASSERT_TRUE(ret, !layout.truncated);
    ASSERT_EQ(ret, layout.gold.x, 11);
    ASSERT_EQ(ret, layout.gold.y, 43);
    ASSERT_EQ(ret, layout.gold.z, 16);
    Pos3 elders[] = {{-17,45,-15}, {16,42,-12}, {-1,53,-1}};
    for (int i = 0; i < 3; i++)
        ASSERT_EQ(ret, compare(&layout.guardians[i], &elders[i]), 0);
    pieces[3].type = -1;
    ASSERT_EQ(ret, getMonumentPieces(pieces, 3, salt, MC_26_4, 0, 0, 0, &layout), 3);
    ASSERT_TRUE(ret, layout.truncated);
    ASSERT_EQ(ret, pieces[3].type, -1);
    int cells = 0;
    for (int i = 0; i < MONUMENT_GRID_SIZE; i++) {
        int owner = layout.cells[i].pieceIndex;
        ASSERT_TRUE(ret, owner == -1 || owner == 1 || owner == 2);
        cells += owner != -1;
    }
    ASSERT_EQ(ret, cells, 9);
    ASSERT_EQ(ret, getMonumentPieces(pieces, 8, salt, MC_1_7, 0, 0, 0, &layout), -1);
    ASSERT_TRUE(ret, !layout.truncated);
    ASSERT_EQ(ret, getMonumentPieces(NULL, 32, salt, MC_26_4, 0, 0, 0, NULL), -1);
    ASSERT_EQ(ret, getMonumentPieces(pieces, 0, salt, MC_26_4, 0, 0, 0, NULL), -1);
    return ret;
}

int main(void)
{
    int failures = test_rooms();
    failures += test_limits();
    return failures != 0;
}
