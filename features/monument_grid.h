#ifndef CUBIOMES_MONUMENT_GRID_H_
#define CUBIOMES_MONUMENT_GRID_H_

#include "monument.h"

enum { OM_ENTRY = 2, OM_CELLS = 46 };

typedef struct {
    uint8_t order[OM_CELLS];
    uint8_t doors[MONUMENT_GRID_SIZE];
    uint8_t taken[MONUMENT_GRID_SIZE];
    int core;
} MonumentGrid;

void monumentMaze(MonumentGrid *g, uint64_t *rng);
int monumentRoomType(const MonumentGrid *g, int cell);

#endif
