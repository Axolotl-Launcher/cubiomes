#include "mansion.h"
#include "mansion_grid.h"
#include "layout_internal.h"

// A template can contain dozens of empty storage chests. Include their
// decoration draws without publishing them as loot or using Piece slots.
enum { M_EMPTY = 255 };
typedef struct {
    uint8_t x, y, z, type;
    const char *mob;
    uint16_t items, count;
} MMarker;
typedef struct {
    const char *name;
    uint8_t sx, sy, sz;
    uint16_t first, count;
} MTemplate;

#include "mansion_data.inc"

typedef struct {
    Piece *list;
    int capacity, count, mc, rot;
    uint64_t seed, rnd;
    Pos3 origin;
    const uint8_t *templates;
    StructureSaltConfig salt;
    JigsawOptions *options;
    Decoration streams[16][16];
} MansionLayout;

const char *getMansionEnchantment(const JigsawItem *item, int *level)
{
    if (!item || !item->name || strcmp(item->name, "iron_axe"))
        return NULL;
    if (level)
        *level = 1;
    return "efficiency";
}

static Pos3 transform(const Piece *p, int x, int y, int z)
{
    int mirror = getMansionMirror(p);
    if (mirror == MANSION_LEFT_RIGHT)
        z = -z;
    if (mirror == MANSION_FRONT_BACK)
        x = -x;
    return add(p->pos, rotate(x, y, z, p->rot));
}

static void marker(MansionLayout *m, Piece *p, const MMarker *a)
{
    Pos3 pos = transform(p, a->x, a->y, a->z);
    const char *table = NULL;
    int slot = -1;
    if (a->type == JIGSAW_CHEST || a->type == JIGSAW_TRAPPED_CHEST || a->type == M_EMPTY) {
        Decoration *stream = streamAt(m->streams, pos, m->mc, m->seed, m->salt);
        uint64_t loot = absNextLong(&stream->random);
        if (a->type == M_EMPTY)
            return;
        if (!a->count) {
            table = "chests/woodland_mansion";
            if (m->mc >= MC_1_13) {
                slot = p->chestCount++;
                p->chestPoses[slot] = (Pos){pos.x, pos.z};
                p->lootTables[slot] = table;
                p->lootSeeds[slot] = loot;
            }
        }
    }
    if (m->options)
        recordMarker(m->options, (JigsawMarker){
            pos, m->count, a->type, slot, table, a->mob,
            a->count ? mItems + a->items : NULL, a->count
        });
}

static int category(int id)
{
    if (id == MT_1X2_C_STAIRS || id == MT_1X2_D_STAIRS)
        return MANSION_STAIRS;
    if ((id >= MT_1X1_AS1 && id <= MT_1X1_AS4) ||
        (id >= MT_1X2_S1 && id <= MT_1X2_SE1) || id == MT_2X2_S1)
        return MANSION_SECRET;
    if (id <= MT_2X2_S1)
        return MANSION_ROOM;
    if (id <= MT_CORRIDOR_FLOOR)
        return MANSION_CORRIDOR;
    if (id >= MT_INDOORS_DOOR_1 && id <= MT_INDOORS_WALL_2)
        return MANSION_PARTITION;
    return MANSION_EXTERIOR;
}

// Build in entrance-local coordinates. Rotate the origin once, then apply
// the room's own orientation and mirror to its extent and markers.
static void place(MansionLayout *m, int id, int x, int y, int z, int rot, int mirror)
{
    if (m->count == m->capacity) {
        if (m->options)
            m->options->truncated = 1;
        return;
    }
    const MTemplate *t = &mTemplates[m->templates[id]];
    Piece *p = &m->list[m->count];
    Pos3 pos = add(m->origin, rotate(x, y, z, m->rot));
    int floorY = id == MT_ROOF ? y - 3 : y;
    *p = (Piece){
        .name = t->name, .pos = pos, .rot = (m->rot + rot) & 3,
        .type = category(id), .depth = floorY >= 19 ? 2 : floorY >= 8,
        .additionalData = mirror << 4
    };
    Pos3 end = transform(p, t->sx - 1, t->sy - 1, t->sz - 1);
    p->bb0 = (Pos3){minInt(pos.x, end.x), pos.y, minInt(pos.z, end.z)};
    p->bb1 = (Pos3){maxInt(pos.x, end.x), end.y, maxInt(pos.z, end.z)};
    for (int i = 0; i < t->count; i++)
        marker(m, p, &mMarkers[t->first + i]);
    m->count++;
}

static int gridX(int col) { return (col - 8) * 8; }
static int gridZ(int row) { return (row - 4) * 8; }

static void wall(MansionLayout *m, int *x, int y, int *z, int dir)
{
    int outward = (dir + 3) & 3;
    place(m, y ? MT_WALL_WINDOW : MT_WALL_FLAT, *x + 7 * mDx[outward], y,
          *z + 7 * mDz[outward], dir ^ 2, 0);
    *x += 8 * mDx[dir];
    *z += 8 * mDz[dir];
}

// Follow the boundary clockwise, keeping the interior on the right.
// The two lower floors leave a two-cell gap for the common entrance.
static void exterior(MansionLayout *m, const MFloor *floor, int y)
{
    int col = 8, row = 5, dir = M_SOUTH;
    int x = 0, z = 16;
    if (y == 19) {
        for (row = 0; row < M_SIDE; row++) {
            for (col = M_SIDE - 1; col >= 0; col--)
                if (mInside(floor, col, row))
                    break;
            if (col >= 0)
                break;
        }
        if (row == M_SIDE)
            return;
        x = gridX(col);
        z = gridZ(row);
        wall(m, &x, y, &z, dir);
    }
    int endX = col, endZ = y == 19 ? row : 4;
    do {
        int nextX = col + mDx[dir], nextZ = row + mDz[dir];
        int left = (dir + 3) & 3;
        if (!mInside(floor, nextX, nextZ)) {
            place(m, MT_WALL_CORNER, x - mDx[dir], y, z - mDz[dir], dir ^ 2, 0);
            x += 6 * mDx[left] - 8 * mDx[dir];
            z += 6 * mDz[left] - 8 * mDz[dir];
            dir = (dir + 1) & 3;
        } else {
            col = nextX;
            row = nextZ;
            if (mInside(floor, col + mDx[left], row + mDz[left])) {
                x += 6 * mDx[dir] + 8 * mDx[left];
                z += 6 * mDz[dir] + 8 * mDz[left];
                dir = left;
                continue;
            }
        }
        if (col != endX || row != endZ || dir != M_SOUTH)
            wall(m, &x, y, &z, dir);
    } while (col != endX || row != endZ || dir != M_SOUTH);
}

typedef struct { int8_t x, z, rot, mirror; } Fit;

static void roofEdge(MansionLayout *m, const MFloor *f, int col, int row, int y, int parapet)
{
    // The four edges and the corner joins are drawn in separate passes.
    static const int sides[] = {M_EAST, M_WEST, M_NORTH, M_SOUTH};
    static const Fit edges[2][4] = {
        {{6,0,0,0}, {0,7,2,0}, {-1,0,3,0}, {6,6,1,0}},
        {{7,0,0,0}, {-1,6,2,0}, {0,-1,3,0}, {6,7,1,0}}
    };
    int x = gridX(col), z = gridZ(row);
    if (!parapet)
        place(m, MT_ROOF, x, y + 3, z, 0, 0);
    for (int i = 0; i < 4; i++) {
        int side = sides[i];
        if (mInside(f, col + mDx[side], row + mDz[side]))
            continue;
        Fit a = edges[parapet][i];
        place(m, parapet ? MT_SMALL_WALL : MT_ROOF_FRONT, x + a.x, y, z + a.z, a.rot, 0);
    }
}

static void roofJoin(MansionLayout *m, const MFloor *f, int col, int row, int y, int parapet)
{
    // East then west. Parapets pair the north edge before the south edge,
    // while roof tiles join south first and can also form inside corners.
    static const Fit joins[3][4] = {
        {{6,6,0,0}, {6,0,3,0}, {0,6,1,0}, {0,0,2,0}},
        {{7,-2,0,0}, {8,7,1,0}, {-2,-1,3,0}, {-1,8,2,0}},
        {{6,5,0,0}, {9,-2,1,0}, {-3,8,3,0}, {0,1,2,0}}
    };
    for (int i = 0; i < 4; i++) {
        int dx = i < 2 ? 1 : -1;
        int dz = ((i & 1) ^ parapet) ? -1 : 1;
        if (mInside(f, col + dx, row))
            continue;
        int inner = mInside(f, col, row + dz);
        if (inner && (parapet || !mInside(f, col + dx, row + dz)))
            continue;
        int id = inner ? MT_ROOF_INNER_CORNER : parapet ? MT_SMALL_WALL_CORNER : MT_ROOF_CORNER;
        Fit a = joins[inner ? 2 : parapet][i];
        place(m, id, gridX(col) + a.x, y, gridZ(row) + a.z, a.rot, 0);
    }
}

static void roof(MansionLayout *m, const MFloor *floor, const MFloor *above, int y)
{
    for (int pass = 0; pass < 3; pass++) {
        for (int z = 0; z < M_SIDE; z++) {
            for (int x = 0; x < M_SIDE; x++) {
                int parapet = above && mInside(above, x, z);
                if (!mInside(floor, x, z) || parapet != (pass == 1))
                    continue;
                if (pass != 2)
                    roofEdge(m, floor, x, z, y, parapet);
                if (pass != 0)
                    roofJoin(m, floor, x, z, y, parapet);
            }
        }
    }
}

static void hall(MansionLayout *m, const MFloor *f, int col, int row, int y)
{
    int x = gridX(col), z = gridZ(row);
    static const int offsets[4][3] = {{1,1,0}, {5,1,1}, {-1,0,5}, {-1,0,-1}};
    const int carpet[] = {MT_CARPET_NORTH, MT_CARPET_EAST,
            y ? MT_CARPET_SOUTH_2 : MT_CARPET_SOUTH_1, y ? MT_CARPET_WEST_2 : MT_CARPET_WEST_1};
    place(m, MT_CORRIDOR_FLOOR, x, y, z, 0, 0);
    for (int d = 0; d < 4; d++) {
        MCell c = mCell(f, col + mDx[d], row + mDz[d]);
        if (c.kind == M_HALL || (c.flags & M_CARPET))
            place(m, carpet[d], x + offsets[d][0], y + offsets[d][1], z + offsets[d][2], 0, 0);
    }
}

static int entrance(MansionLayout *m, const MFloor *f, int x, int z)
{
    MCell c = f->at[z][x];
    if (!(c.flags & M_ORIGIN))
        return M_NONE;
    int dirs[4], n = 0;
    if (c.flags & M_DOOR) {
        for (int d = 0; d < 4; d++)
            if (mCell(f, x + mDx[d], z + mDz[d]).kind == M_HALL)
                dirs[n++] = d;
    }
    return n ? dirs[nextInt(&m->rnd, n)] : M_SECRET;
}

static void partitions(MansionLayout *m, const MFloor *f, int col, int row, int y, int door)
{
    // Shared walls belong to the cell on their east or north side. Halls
    // have no walls of their own, so include the remaining exposed edges.
    static const int order[] = {M_WEST, M_EAST, M_SOUTH, M_NORTH};
    static const Fit walls[] = {{-1,0,0,0}, {7,0,0,0}, {6,7,1,0}, {6,-1,1,0}};
    MCell c = f->at[row][col];
    for (int i = 0; i < 4; i++) {
        int d = order[i];
        int x = col + mDx[d], z = row + mDz[d];
        MCell neighbor = mCell(f, x, z);
        if (d == M_WEST || d == M_SOUTH) {
            if (!mInside(f, x, z) || c.id == neighbor.id)
                continue;
        } else if (neighbor.kind != M_HALL || (c.flags & M_CARPET)) {
            continue;
        }
        int id = door == d ? MT_INDOORS_DOOR_1 : MT_INDOORS_WALL_1;
        Fit a = walls[i];
        place(m, id + (y > 0), gridX(col) + a.x, y, gridZ(row) + a.z, a.rot, 0);
    }
}

// The front of a room is its east edge unless the door is on the short
// side of a double room. Transforms are relative to the cell with the door.
static Fit roomFit(int area, int door, int partner)
{
    static const Fit single[] = {{0,6,3,0}, {0,0,0,0}, {6,0,1,0}, {6,6,2,0}, {0,0,0,0}};
    static const Fit front[] = {{6,14,2,0}, {-8,6,3,0}, {0,-8,0,0}, {14,0,1,0}};
    // First entry extends clockwise from the door, second anticlockwise.
    static const Fit side[4][2] = {
        {{0,6,3,0}, {6,6,1,MANSION_FRONT_BACK}},
        {{0,0,0,0}, {0,6,0,MANSION_LEFT_RIGHT}},
        {{6,0,1,0}, {0,0,1,MANSION_LEFT_RIGHT}},
        {{6,6,2,0}, {6,0,0,MANSION_FRONT_BACK}}
    };
    if (area == 1)
        return single[door];
    if (door == M_SECRET)
        return area == 2 && partner == M_EAST ? front[M_WEST] : single[M_EAST];
    if (area == 2 && partner == (door ^ 2))
        return front[door];
    Fit fit = side[door][partner != ((door + 1) & 3)];
    if (area == 4) {
        fit.x -= 8 * mDx[door];
        fit.z -= 8 * mDz[door];
        if (door == M_NORTH && partner == M_WEST) {
            fit.rot = 3;
            fit.mirror = MANSION_LEFT_RIGHT;
        }
    }
    return fit;
}

static int roomTemplate(MansionLayout *m, MCell c, int upper, int door, int partner)
{
    if (c.area == 1) {
        // The ordinary choice is drawn even for a secret room.
        int variants = upper && m->mc < MC_1_21_6 ? 4 : 5;
        int id = (upper ? MT_1X1_B1 : MT_1X1_A1) + nextInt(&m->rnd, variants);
        return door == M_SECRET ? MT_1X1_AS1 + nextInt(&m->rnd, 4) : id;
    }
    if (c.area == 4) {
        if (door == M_SECRET)
            return MT_2X2_S1;
        return upper ? MT_2X2_B1 + nextInt(&m->rnd, 5) : MT_2X2_A1 + nextInt(&m->rnd, 4);
    }
    if (door == M_SECRET)
        return upper ? MT_1X2_SE1 + nextInt(&m->rnd, 1) : MT_1X2_S1 + nextInt(&m->rnd, 2);
    int front = partner == (door ^ 2);
    if (c.flags & M_STAIRS)
        return front ? MT_1X2_D_STAIRS : MT_1X2_C_STAIRS;
    if (front)
        return (upper ? MT_1X2_D1 : MT_1X2_B1) + nextInt(&m->rnd, 5);
    return upper ? MT_1X2_C1 + nextInt(&m->rnd, 4) : MT_1X2_A1 + nextInt(&m->rnd, 9);
}

static void interior(MansionLayout *m, const MFloor *f, int y)
{
    for (int z = 0; z < M_SIDE; z++)
        for (int x = 0; x < M_SIDE; x++)
            if (f->at[z][x].kind == M_HALL)
                hall(m, f, x, z, y);
    for (int z = 0; z < M_SIDE; z++) {
        for (int x = 0; x < M_SIDE; x++) {
            MCell c = f->at[z][x];
            if (c.kind != M_ROOM && !(y == 19 && c.kind == M_LANDING))
                continue;
            int door = entrance(m, f, x, z);
            partitions(m, f, x, z, y, door);
            if (door == M_NONE)
                continue;
            int partner = c.area == 2 ? mPartner(f, x, z) : M_NONE;
            if (c.area == 4 && door != M_SECRET) {
                partner = (door + 1) & 3;
                if (mCell(f, x + mDx[partner], z + mDz[partner]).id != c.id)
                    partner ^= 2;
            }
            int id = roomTemplate(m, c, y > 0, door, partner);
            Fit fit = roomFit(c.area, door, partner);
            place(m, id, gridX(x) + fit.x, y, gridZ(z) + fit.z, fit.rot, fit.mirror);
        }
    }
}

static int foundation(int mc, uint64_t seed, Pos3 origin, int rot,
        const JigsawOptions *opts, int *lowest)
{
    JgSurface *sampler = NULL;
    if (!opts || !opts->height) {
        sampler = newLayoutSurface(mc, opts ? opts->flags : 0, seed);
        if (!sampler)
            return 0;
    }
    int dx = (rot == 1 || rot == 2) ? -5 : 5;
    int dz = rot >= 2 ? -5 : 5;
    int lower = mc < MC_1_18 ? 0 : -64;
    int upper = mc < MC_1_18 ? 256 : 320;
    int low = upper;
    for (int i = 0; i < 4; i++) {
        int x = origin.x + ((i & 1) ? dx : 0);
        int z = origin.z + ((i & 2) ? dz : 0);
        int y = sampler ? jigsawSurfaceY(sampler, x, z) : opts->height(opts->data, x, z);
        if (y < lower || y > upper) {
            free(sampler);
            return 0;
        }
        low = minInt(low, y);
    }
    free(sampler);
    *lowest = low - 1; // First occupied block, not the first free one.
    return 1;
}

int isViableMansionTerrain(const Generator *g, int posX, int posZ)
{
    if (!g || g->mc < MC_1_11 || posX < -30000000 || posX > 30000000 ||
        posZ < -30000000 || posZ > 30000000)
        return 0;
    StructureVariant sv;
    getVariant(&sv, Mansion, g->mc, g->seed, posX, posZ, -1);
    JigsawOptions opts = {.flags = g->flags};
    Pos3 origin = {(posX & ~15) + 7, 0, (posZ & ~15) + 7};
    int lowest;
    return foundation(g->mc, g->seed, origin, sv.rotation, &opts, &lowest) && lowest >= 60;
}

int getMansionPieces(Piece *list, int n, StructureSaltConfig salt,
        int mc, uint64_t seed, int posX, int posZ, JigsawOptions *options)
{
    resetLayoutOptions(options);
    if (!list || n <= 0 || mc < MC_1_11 ||
        posX < -30000000 || posX > 30000000 || posZ < -30000000 || posZ > 30000000)
        return -1;
    MansionLayout m = {
        .list = list, .capacity = n, .mc = mc, .seed = seed, .salt = salt,
        .options = options, .origin = {(posX & ~15) + 7, 0, (posZ & ~15) + 7}
    };
    for (size_t i = 0; i < sizeof(mVersions) / sizeof(*mVersions); i++) {
        if (mc >= mVersions[i].mc) {
            m.templates = mVersions[i].map;
            break;
        }
    }
    m.rnd = chunkGenerateRnd(seed, posX >> 4, posZ >> 4);
    if (mc < MC_1_13)
        next(&m.rnd, 32); // old MapGenStructure draws before creating a start
    m.rot = nextInt(&m.rnd, 4);
    int lowest;
    if (!m.templates || !foundation(mc, seed, m.origin, m.rot, options, &lowest))
        return -1;
    // The probe stays at offset 7 even in releases that placed at 8.
    if (mc <= MC_1_18) {
        m.origin.x++;
        m.origin.z++;
    }
    m.origin.y = lowest + (mc <= MC_1_18 && mc != MC_1_14);

    MFloor floors[3];
    mansionFloorPlan(floors, &m.rnd);
    place(&m, MT_ENTRANCE, -9, 0, 0, 0, 0);
    exterior(&m, floors, 0);
    exterior(&m, floors, 8);
    exterior(&m, floors + 2, 19);
    roof(&m, floors, floors + 2, 16);
    roof(&m, floors + 2, NULL, 27);
    interior(&m, floors, 0);
    interior(&m, floors + 1, 8);
    interior(&m, floors + 2, 19);
    return m.count;
}
