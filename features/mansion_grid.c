#include "mansion_grid.h"

#include <string.h>

typedef struct { int x, z; } Spot;

static void reserve(MFloor *floor, int x, int z, int kind)
{
    if (mCell(floor, x, z).kind == M_CLEAR)
        floor->at[z][x].kind = kind;
}

// Grow a two-cell segment at a time. Room candidates are reserved on the
// way back up, so a deeper branch can cross a future room.
static void corridor(MFloor *floor, int x, int z, int dir, int depth, uint64_t *rnd)
{
    if (!depth)
        return;
    int dx = mDx[dir], dz = mDz[dir];
    int endX = x + dx, endZ = z + dz;
    floor->at[z][x].kind = M_HALL;
    reserve(floor, endX, endZ, M_HALL);
    for (int i = 0; i < 8; i++) {
        // The horizontal data value order starts at south.
        int turn = (nextInt(rnd, 4) + M_SOUTH) & 3;
        if (turn == (dir ^ 2) || (turn == M_EAST && nextBoolean(rnd)))
            continue;
        int nx = endX + mDx[turn], nz = endZ + mDz[turn];
        if (mCell(floor, nx, nz).kind || mCell(floor, nx + mDx[turn], nz + mDz[turn]).kind)
            continue;
        corridor(floor, nx, nz, turn, depth - 1, rnd);
        break;
    }
    for (int side = -1; side <= 1; side += 2) {
        int sx = side * dz, sz = side * dx;
        reserve(floor, x + sx, z + sz, M_ROOM);
        reserve(floor, endX + sx, endZ + sz, M_ROOM);
        reserve(floor, x + 2 * sx, z + 2 * sz, M_ROOM);
    }
    reserve(floor, endX + dx, endZ + dz, M_ROOM);
}

static void closeGaps(MFloor *floor)
{
    int changed;
    do {
        changed = 0;
        for (int z = 0; z < M_SIDE; z++) {
            for (int x = 0; x < M_SIDE; x++) {
                if (floor->at[z][x].kind != M_CLEAR)
                    continue;
                int edges = 0, corners = 0;
                for (int d = 0; d < 4; d++) {
                    edges += mInside(floor, x + mDx[d], z + mDz[d]);
                    corners += mInside(floor, x + mDx[d] - mDz[d], z + mDx[d] + mDz[d]);
                }
                if (edges >= 3 || (edges == 2 && corners <= 1)) {
                    floor->at[z][x].kind = M_ROOM;
                    changed = 1;
                }
            }
        }
    } while (changed);
}

static int available(const MFloor *floor, int x, int z)
{
    MCell c = mCell(floor, x, z);
    return c.kind == M_ROOM && !c.id;
}

static int nearHall(const MFloor *floor, int x, int z)
{
    for (int d = 0; d < 4; d++)
        if (mCell(floor, x + mDx[d], z + mDz[d]).kind == M_HALL)
            return 1;
    return 0;
}

static void claim(MFloor *floor, int x, int z, int id, uint64_t *rnd)
{
    // The order is significant. Only three of the four possible 2x2
    // footprints are considered from any given starting cell.
    static const Spot offsets[] = {
        {1,1}, {-1,1}, {-1,-1}, {1,0}, {0,1}, {-1,0}, {0,-1}
    };
    int dx = 0, dz = 0;
    for (int i = 0; i < 7; i++) {
        int a = offsets[i].x, b = offsets[i].z;
        if (available(floor, x + a, z + b) && available(floor, x + a, z)
            && available(floor, x, z + b)) {
            dx = a;
            dz = b;
            break;
        }
    }
    int x0 = x + (dx < 0 ? dx : 0), x1 = x + (dx > 0 ? dx : 0);
    int z0 = z + (dz < 0 ? dz : 0), z1 = z + (dz > 0 ? dz : 0);
    int area = (x1 - x0 + 1) * (z1 - z0 + 1);
    for (int j = z0; j <= z1; j++) {
        for (int i = x0; i <= x1; i++) {
            floor->at[j][i].id = id;
            floor->at[j][i].area = area;
        }
    }

    // Even a single-cell room makes both draws. A room without a door
    // gets a fixed origin and will use a secret template.
    int a = nextBoolean(rnd) ? x0 : x1;
    int b = nextBoolean(rnd) ? z0 : z1;
    for (int i = 0; i < 4; i++) {
        if (nearHall(floor, a, b)) {
            floor->at[b][a].flags = M_ORIGIN | M_DOOR;
            return;
        }
        if (i != 1)
            a = x0 + x1 - a;
        b = z0 + z1 - b;
    }
    floor->at[z0][x0].flags = M_ORIGIN;
}

static void rooms(MFloor *floor, uint64_t *rnd)
{
    Spot list[M_SIDE * M_SIDE];
    int size = 0, id = 10;
    for (int z = 0; z < M_SIDE; z++)
        for (int x = 0; x < M_SIDE; x++)
            if (floor->at[z][x].kind == M_ROOM)
                list[size++] = (Spot){x, z};
    for (int i = size; i > 1; i--) {
        int j = nextInt(rnd, i);
        Spot tmp = list[j];
        list[j] = list[i - 1];
        list[i - 1] = tmp;
    }
    for (int i = 0; i < size; i++) {
        Spot s = list[i];
        if (available(floor, s.x, s.z))
            claim(floor, s.x, s.z, id++, rnd);
    }
}

static void attic(MFloor *top, MFloor *middle, uint64_t *rnd)
{
    Spot stairs[M_SIDE * M_SIDE];
    int count = 0;
    for (int z = 0; z < M_SIDE; z++) {
        for (int x = 0; x < M_SIDE; x++) {
            MCell c = middle->at[z][x];
            if (c.area == 2 && (c.flags & M_DOOR))
                stairs[count++] = (Spot){x,z};
            if (!mInside(middle, x, z))
                top->at[z][x].kind = M_BLOCKED;
        }
    }
    if (!count)
        goto empty;
    Spot a = stairs[nextInt(rnd, count)];
    int dir = mPartner(middle, a.x, a.z);
    if (dir == M_NONE)
        goto empty;
    int bx = a.x + mDx[dir], bz = a.z + mDz[dir];
    top->at[a.z][a.x].kind = M_LANDING;
    top->at[bz][bx] = (MCell){.kind = M_LANDING, .flags = M_CARPET};
    int exits[4], n = 0;
    for (int d = 0; d < 4; d++)
        if (mCell(top, bx + mDx[d], bz + mDz[d]).kind == M_CLEAR)
            exits[n++] = d;
    if (!n)
        goto empty;
    middle->at[a.z][a.x].flags |= M_STAIRS;
    dir = exits[nextInt(rnd, n)];
    corridor(top, bx + mDx[dir], bz + mDz[dir], dir, 4, rnd);
    closeGaps(top);
    rooms(top, rnd);
    return;

empty:
    for (int z = 0; z < M_SIDE; z++)
        for (int x = 0; x < M_SIDE; x++)
            top->at[z][x].kind = M_BLOCKED;
}

void mansionFloorPlan(MFloor floors[3], uint64_t *rnd)
{
    memset(floors, 0, 3 * sizeof(*floors));
    MFloor *base = &floors[0];
    for (int z = 0; z < M_SIDE; z++) {
        for (int x = 0; x < M_SIDE; x++) {
            if (z < 2 || z > 8 || (x >= 9 && z <= 7))
                base->at[z][x].kind = M_BLOCKED;
        }
    }
    for (int z = 2; z <= 7; z++)
        base->at[z][8].kind = M_HALL;
    for (int z = 4; z <= 5; z++) {
        base->at[z][6].kind = M_ROOM;
        base->at[z][7].kind = M_LANDING;
        base->at[z][8] = (MCell){.kind = M_LANDING, .flags = M_CARPET};
    }
    base->at[3][6].kind = base->at[6][6].kind = M_HALL;
    corridor(base, 7, 2, M_WEST, 6, rnd);
    corridor(base, 7, 7, M_WEST, 6, rnd);
    corridor(base, 5, 3, M_WEST, 3, rnd);
    corridor(base, 5, 6, M_WEST, 3, rnd);
    closeGaps(base);
    floors[1] = *base;
    rooms(&floors[0], rnd);
    rooms(&floors[1], rnd);
    attic(&floors[2], &floors[1], rnd);
}
