#include "monument_grid.h"
#include "layout_internal.h"
#include "piece.h"

static const struct {
    const char *name;
    int x, y, z; // size in cells for maze rooms
} types[] = {
    [MONUMENT_BUILDING]   = {"monument/building", 0, 0, 0},
    [MONUMENT_ENTRY]      = {"monument/entry", 1, 1, 1},
    [MONUMENT_CORE]       = {"monument/core", 2, 2, 2},
    [MONUMENT_DOUBLE_XY]  = {"monument/double_xy", 2, 2, 1},
    [MONUMENT_DOUBLE_YZ]  = {"monument/double_yz", 1, 2, 2},
    [MONUMENT_DOUBLE_Z]   = {"monument/double_z", 1, 1, 2},
    [MONUMENT_DOUBLE_X]   = {"monument/double_x", 2, 1, 1},
    [MONUMENT_DOUBLE_Y]   = {"monument/double_y", 1, 2, 1},
    [MONUMENT_SPONGE]     = {"monument/sponge", 1, 1, 1},
    [MONUMENT_SIMPLE]     = {"monument/simple", 1, 1, 1},
    [MONUMENT_WING]       = {"monument/wing", 0, 0, 0},
    [MONUMENT_PENTHOUSE]  = {"monument/penthouse", 0, 0, 0}
};

Pos3 getMonumentPosition(const Piece *p, int x, int y, int z)
{
    rotPos(p->bb0, p->bb1, &x, &z, p->rot);
    return (Pos3){x, p->bb0.y + y, z};
}

typedef struct {
    MonumentGrid grid;
    MonumentLayout *layout;
    Piece *list;
    int n, capacity;
    uint64_t rnd;
} Building;

static void addPiece(Building *b, int type, int design, int cell,
        int x, int y, int z, int sx, int sy, int sz)
{
    int index = b->n++;
    if (index >= b->capacity)
        return;
    Pos3 a = getMonumentPosition(b->list, x, y, z);
    Pos3 end = getMonumentPosition(b->list, x + sx - 1, y + sy - 1, z + sz - 1);
    b->list[index] = (Piece){
        .name = types[type].name, .type = type, .rot = b->list->rot,
        .depth = y / 4, .additionalData = design, .pos = a,
        .bb0 = {minInt(a.x, end.x), a.y, minInt(a.z, end.z)},
        .bb1 = {maxInt(a.x, end.x), end.y, maxInt(a.z, end.z)}
    };
    if (b->layout)
        b->layout->rooms[index].cell = cell;
}

static void addRoom(Building *b, int cell, int type)
{
    int sx = types[type].x, sy = types[type].y, sz = types[type].z;
    for (int y = 0; y < sy; y++)
        for (int z = 0; z < sz; z++)
            for (int x = 0; x < sx; x++) {
                int i = cell + x + 5*z + 25*y;
                b->grid.taken[i] = 1;
                if (b->layout && b->n < b->capacity)
                    b->layout->cells[i] = (MonumentCell){b->n, b->grid.doors[i]};
            }
    int design = type == MONUMENT_SIMPLE ? nextInt(&b->rnd, 3) : 0;
    addPiece(b, type, design, cell, 9 + 8*(cell%5), 4*(cell/25),
             22 + 8*(cell/5%5), 8*sx, 4*sy, 8*sz);
}

static int inChunk(Pos3 pos, int x, int z)
{
    return (pos.x >> 4) == x && (pos.z >> 4) == z;
}

// Each intersected chunk rolls all 36 columns in order, even the ones
// that fall outside its clipping box. Only the selected blocks are kept.
static int sponges(const Piece *p, MonumentRoom *room, RandomSource *r, int cx, int cz)
{
    int count = 0;
    for (int x = 1; x <= 6; x++)
        for (int z = 1; z <= 6; z++) {
            if (!absNextInt(r, 3))
                continue;
            int lower = absNextInt(r, 4) == 0;
            if (!inChunk(getMonumentPosition(p, x, 3, z), cx, cz))
                continue;
            uint64_t bit = UINT64_C(1) << (x - 1 + 6*(z - 1));
            room->sponges[1] |= bit;
            if (lower)
                room->sponges[0] |= bit;
            count += 1 + lower;
        }
    return count;
}

static void decorate(Building *b, StructureSaltConfig salt, int mc, uint64_t seed)
{
    MonumentLayout *out = b->layout;
    // Up to 4x4 chunks intersect the 40x32 maze. Only sponge rooms and
    // non-default simple rooms draw from these streams.
    for (int cx = b->list->bb0.x >> 4; cx <= b->list->bb1.x >> 4; cx++)
        for (int cz = b->list->bb0.z >> 4; cz <= b->list->bb1.z >> 4; cz++) {
            RandomSource r = {.type = mc < MC_1_18 ? JAVA_RANDOM : XOROSHIRO_J};
            uint64_t s = getPopulationSeed(mc, seed, cx * 16, cz * 16);
            absSetSeed(&r, s + 10000ULL * salt.generationStep + salt.decoratorIndex);
            for (int i = 1; i < b->n; i++) {
                Piece *p = b->list + i;
                if (cx < (p->bb0.x >> 4) || cx > (p->bb1.x >> 4) ||
                    cz < (p->bb0.z >> 4) || cz > (p->bb1.z >> 4))
                    continue;
                MonumentRoom *room = out->rooms + i;
                if (p->type == MONUMENT_SPONGE) {
                    out->spongeCount += sponges(p, room, &r, cx, cz);
                } else if (p->type == MONUMENT_SIMPLE && p->additionalData && absNextBoolean(&r)) {
                    int mask = out->cells[room->cell].openings;
                    if (mask & (MONUMENT_UP | MONUMENT_DOWN) || !(mask & (mask-1)))
                        continue;
                    for (int bit = 0; bit < 4; bit++) {
                        Pos3 a = getMonumentPosition(p, 3 + bit%2, 1, 3 + bit/2);
                        if (inChunk(a, cx, cz))
                            room->pillar |= 1 << bit;
                    }
                }
            }
        }
    out->decorated = 1;
}

static void landmarks(Building *b)
{
    int wing = 0;
    for (int i = 1; i < b->n; i++) {
        Piece *p = b->list + i;
        if (p->type == MONUMENT_CORE) {
            b->layout->gold = add(p->bb0, (Pos3){7, 4, 7});
        } else if (p->type == MONUMENT_WING) {
            b->layout->guardians[wing++] = p->additionalData ?
                getMonumentPosition(p, 11, 5, 13) : getMonumentPosition(p, 11, 2, 16);
        } else if (p->type == MONUMENT_PENTHOUSE) {
            b->layout->guardians[2] = getMonumentPosition(p, 6, 1, 6);
        }
    }
}

int getMonumentPieces(Piece *list, int n, StructureSaltConfig salt, int mc,
        uint64_t seed, int posX, int posZ, MonumentLayout *out)
{
    if (out) {
        memset(out, 0, sizeof(*out));
        for (int i = 0; i < MONUMENT_GRID_SIZE; i++)
            out->cells[i].pieceIndex = -1;
        for (int i = 0; i < MONUMENT_MAX_PIECES; i++)
            out->rooms[i].cell = -1;
    }
    if (!list || n <= 0 || mc < MC_1_8 || posX < -30000000 || posX > 30000000 ||
        posZ < -30000000 || posZ > 30000000)
        return -1;

    Building b = {.list = list, .n = 1, .capacity = n, .layout = out,
        .rnd = chunkGenerateRnd(seed, posX >> 4, posZ >> 4)};
    int offset = mc < MC_1_13 ? 21 : 29;
    Pos3 base = {(posX & ~15) - offset, 39, (posZ & ~15) - offset};
    *list = (Piece){.name = types[MONUMENT_BUILDING].name, .type = MONUMENT_BUILDING,
        .rot = nextInt(&b.rnd, 4), .bb0 = base, .bb1 = add(base, (Pos3){57, 22, 57})};
    list->pos = getMonumentPosition(list, 0, 0, 0);

    monumentMaze(&b.grid, &b.rnd);
    addRoom(&b, OM_ENTRY, MONUMENT_ENTRY);
    addRoom(&b, b.grid.core, MONUMENT_CORE);
    for (int i = 0; i < OM_CELLS; i++) {
        int cell = b.grid.order[i];
        if (!b.grid.taken[cell])
            addRoom(&b, cell, monumentRoomType(&b.grid, cell));
    }
    int wing = next(&b.rnd, 32) & 1;
    addPiece(&b, MONUMENT_WING, wing, -1, 1, 1, 1, 23, 8, 21);
    addPiece(&b, MONUMENT_WING, wing ^ 1, -1, 34, 1, 1, 23, 8, 21);
    addPiece(&b, MONUMENT_PENTHOUSE, 0, -1, 22, 13, 22, 14, 5, 14);
    if (out)
        out->truncated = b.n > n;
    b.n = minInt(b.n, n);
    if (out) {
        landmarks(&b);
        if (mc >= MC_1_13)
            decorate(&b, salt, mc, seed);
    }
    return b.n;
}
