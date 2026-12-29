#ifndef CUBIOMES_LAYOUT_INTERNAL_H_
#define CUBIOMES_LAYOUT_INTERNAL_H_

#include "jigsaw.h"
#include "jigsaw_surface.h"

#include <stdlib.h>
#include <string.h>

static inline int minInt(int a, int b) { return a < b ? a : b; }
static inline int maxInt(int a, int b) { return a > b ? a : b; }

static inline Pos3 rotate(int x, int y, int z, int rot)
{
    switch (rot) {
    case 1: return (Pos3){-z, y, x};
    case 2: return (Pos3){-x, y, -z};
    case 3: return (Pos3){z, y, -x};
    default: return (Pos3){x, y, z};
    }
}

// The game averages the inclusive bounds with integer division toward zero.
static inline Pos3 footprintCenter(int x, int z, int rot, int width, int depth, Pos3 anchor)
{
    Pos3 end = rotate(width-1, 0, depth-1, rot);
    Pos3 delta = rotate(anchor.x, 0, anchor.z, rot);
    return (Pos3){(2 * (x - delta.x) + end.x) / 2, 0,
                  (2 * (z - delta.z) + end.z) / 2};
}

static inline Pos3 campCenter(int x, int z, uint64_t *rng)
{
    // All 18 biome variants use the same footprints. Only tents 3 and 8
    // are six blocks wide. Height is projected at the rotated center.
    int rot = nextInt(rng, 4);
    int tent = 1 + nextInt(rng, 10);
    return footprintCenter(x, z, rot, tent == 3 || tent == 8 ? 6 : 8, 8, (Pos3){0});
}

static inline Pos3 add(Pos3 a, Pos3 b)
{
    return (Pos3){a.x + b.x, a.y + b.y, a.z + b.z};
}

// Each target chunk gets an independent decoration stream. A 233-block
// diameter intersects at most 16 chunks on each axis, so the low four bits
// uniquely identify a chunk within a layout.
typedef struct {
    RandomSource random;
    int ready, estimated;
} Decoration;

static inline Decoration *streamAt(Decoration streams[16][16], Pos3 pos, int mc,
                            uint64_t seed, StructureSaltConfig salt)
{
    Decoration *stream = &streams[(pos.x >> 4) & 15][(pos.z >> 4) & 15];
    if (!stream->ready) {
        uint64_t population = getPopulationSeed(mc, seed, pos.x & ~15, pos.z & ~15);
        stream->random.type = mc < MC_1_18 ? JAVA_RANDOM : XOROSHIRO_J;
        absSetSeed(&stream->random, population + salt.decoratorIndex + 10000ULL * salt.generationStep);
        stream->ready = 1;
    }
    return stream;
}

static inline void recordMarker(JigsawOptions *out, JigsawMarker marker)
{
    int index = out->markerCount++;
    if (out->markers && index < out->markerCapacity)
        out->markers[index] = marker;
}

static inline void resetLayoutOptions(JigsawOptions *options)
{
    if (options) {
        options->markerCount = options->truncated = 0;
        memset(options->professions, 0, sizeof(options->professions));
    }
}

static inline JgSurface *newLayoutSurface(int mc, int flags, uint64_t seed)
{
    JgSurface *s = calloc(1, sizeof(*s));
    if (s) {
        setupTerrainNoise(&s->noise, mc, flags);
        initTerrainNoise(&s->noise, seed, DIM_OVERWORLD);
    }
    return s;
}

#endif
