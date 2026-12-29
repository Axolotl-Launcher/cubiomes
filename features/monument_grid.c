#include "monument_grid.h"

// Two floors of 5x4 cells plus a 3x2 attic. Slots are numbered with a
// stride of 25, leaving an unused row between successive floors.
static int present(int cell)
{
    if (cell < 0 || cell >= MONUMENT_GRID_SIZE)
        return 0;
    if (cell < 50)
        return cell % 25 < 20;
    return cell < 60 && cell % 5 >= 1 && cell % 5 <= 3;
}

static const int delta[6] = {-25, 25, 5, -5, -1, 1};

static int adjacent(int cell, int d)
{
    if ((d == 4 && cell % 5 == 0) || (d == 5 && cell % 5 == 4))
        return -1;
    int other = cell + delta[d];
    return present(other) ? other : -1;
}

// With the candidate edge closed, reaching the opposite end is equivalent
// to both ends still reaching the entry. Single-ended annexes do not
// contribute alternative paths. Their openings are added after pruning.
static int connected(const MonumentGrid *g, int from, int to)
{
    uint8_t visited[MONUMENT_GRID_SIZE] = {0};
    int stack[OM_CELLS], size = 1;
    stack[0] = from;
    visited[from] = 1;
    while (size) {
        int cell = stack[--size];
        for (int d = 0; d < 6; d++) {
            if (!(g->doors[cell] & (1 << d)))
                continue;
            int next = cell + delta[d];
            if (next == to)
                return 1;
            if (!visited[next]) {
                stack[size++] = next;
                visited[next] = 1;
            }
        }
    }
    return 0;
}

void monumentMaze(MonumentGrid *g, uint64_t *rng)
{
    *g = (MonumentGrid){.core = 10 + nextInt(rng, 4)};
    int count = 0;
    for (int i = 0; i < MONUMENT_GRID_SIZE; i++) {
        if (!present(i))
            continue;
        g->order[count++] = i;
        for (int d = 0; d < 6; d++)
            if (adjacent(i, d) >= 0)
                g->doors[i] |= 1 << d;
    }
    for (int i = count - 1; i > 0; i--) {
        int j = nextInt(rng, i + 1);
        uint8_t tmp = g->order[i];
        g->order[i] = g->order[j];
        g->order[j] = tmp;
    }
    for (int i = 0; i < count; i++) {
        int cell = g->order[i], removed = 0;
        for (int j = 0; j < 5 && removed < 2; j++) {
            int d = nextInt(rng, 6);
            if (!(g->doors[cell] & (1 << d)))
                continue;
            int next = cell + delta[d];
            g->doors[cell] ^= 1 << d;
            g->doors[next] ^= 1 << (d ^ 1);
            if (connected(g, cell, next)) {
                removed++;
            } else {
                g->doors[cell] |= 1 << d;
                g->doors[next] |= 1 << (d ^ 1);
            }
        }
    }
    g->doors[25] |= MONUMENT_FRONT;
    g->doors[29] |= MONUMENT_FRONT;
    g->doors[52] |= MONUMENT_UP;
}

static int canJoin(const MonumentGrid *g, int cell, int d)
{
    int other = adjacent(cell, d);
    return other >= 0 && (g->doors[cell] & (1 << d)) && !g->taken[other];
}

// Fit in priority order. For a two-story room both shafts must be open.
// The connecting wall on the upper floor can be closed in the maze.
int monumentRoomType(const MonumentGrid *g, int cell)
{
    int east = canJoin(g, cell, 5), back = canJoin(g, cell, 2);
    int up = canJoin(g, cell, 1);
    if (up && east && canJoin(g, cell + 1, 1))
        return MONUMENT_DOUBLE_XY;
    if (up && back && canJoin(g, cell + 5, 1))
        return MONUMENT_DOUBLE_YZ;
    if (back)
        return MONUMENT_DOUBLE_Z;
    if (east)
        return MONUMENT_DOUBLE_X;
    if (up)
        return MONUMENT_DOUBLE_Y;
    if (!(g->doors[cell] & ~MONUMENT_DOWN))
        return MONUMENT_SPONGE;
    return MONUMENT_SIMPLE;
}
