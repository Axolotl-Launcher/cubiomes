#ifndef CUBIOMES_JIGSAW_SURFACE_H_
#define CUBIOMES_JIGSAW_SURFACE_H_

#include "../terrainnoise.h"

// Adjacent lookups share 4x8x4 cells.
typedef struct {
    int x, z, ready;
    double depth, factor, jagged;
    uint64_t sampled, finished;
    double slope[41], density[41];
} JgColumn;

typedef struct {
    int gx, gy, gz, x, y, z, level, ready;
} JgAquifer;

typedef struct {
    int x, z, level, ready;
} JgLevel;

typedef struct {
    TerrainNoise noise;
    JgColumn cache[16][16];
    Xoroshiro aquifer;
    PerlinNoise octaves[6];
    DoublePerlinNoise barrier, floodedness, spread;
    JgAquifer cells[8][8][8];
    JgLevel levels[32][32];
    int initialized;
} JgSurface;

// Borrowed until the next request for another world on this thread.
JgSurface *layoutSurface(int mc, uint32_t flags, uint64_t seed);
int jigsawFluidCeiling(JgSurface *s, int x, int z);
int jigsawAquifer(JgSurface *s, int x, int y, int z, double density);
int jigsawSurfaceY(JgSurface *surface, int x, int z);

#endif
