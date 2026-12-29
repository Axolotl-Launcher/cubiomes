#ifndef CUBIOMES_MANSION_GRID_H_
#define CUBIOMES_MANSION_GRID_H_

#include "../rng.h"

/* Private floor plan. Each cell spans eight blocks in the local XZ plane.
 * Room IDs identify shared walls and are local to one floor. */
enum { M_SIDE = 11 };
enum { M_CLEAR, M_HALL, M_ROOM, M_LANDING, M_BLOCKED };
enum { M_ORIGIN = 1, M_DOOR = 2, M_STAIRS = 4, M_CARPET = 8 };
enum { M_NORTH, M_EAST, M_SOUTH, M_WEST, M_SECRET, M_NONE };

typedef struct {
    uint8_t kind, id, area, flags;
} MCell;

typedef struct {
    MCell at[M_SIDE][M_SIDE]; // [z][x]
} MFloor;

static const int mDx[] = {0, 1, 0, -1};
static const int mDz[] = {-1, 0, 1, 0};

static inline MCell mCell(const MFloor *floor, int x, int z)
{
    if ((unsigned)x >= M_SIDE || (unsigned)z >= M_SIDE)
        return (MCell){.kind = M_BLOCKED};
    return floor->at[z][x];
}

static inline int mInside(const MFloor *floor, int x, int z)
{
    int kind = mCell(floor, x, z).kind;
    return kind != M_CLEAR && kind != M_BLOCKED;
}

static inline int mPartner(const MFloor *floor, int x, int z)
{
    int id = floor->at[z][x].id;
    for (int d = 0; d < 4; d++)
        if (mCell(floor, x + mDx[d], z + mDz[d]).id == id)
            return d;
    return M_NONE;
}

void mansionFloorPlan(MFloor floors[3], uint64_t *rnd);

#endif
