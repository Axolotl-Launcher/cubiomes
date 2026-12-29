#ifndef CUBIOMES_DATAPACK_STRUCTURES_H_
#define CUBIOMES_DATAPACK_STRUCTURES_H_

#include "internal.h"

#define DP_SET_SIZE 256
#define DP_MAX_SETS 512

typedef struct {
    int x, z;
    Pos3 anchor;
    int weight, empty, estimated;
} Root;

typedef struct {
    enum { ABSOLUTE_Y, ABOVE_BOTTOM, BELOW_TOP } kind;
    int value;
} Height;

typedef struct {
    int type, village, uniform, project, estimated;
    Height minY, maxY;
    Root *roots;
    int count, total;
} Start;

typedef struct {
    const char *id;
    BiomeSet biomes;
    unsigned dims;
    Start start;
} Structure;

typedef struct {
    int index, weight;
} Choice;

typedef struct Placement {
    int spacing, separation, triangular, salt, reduction;
    float frequency;
    struct Placement *exclude;
    int radius;
    int count, spread, distance;
    BiomeSet preferred;
    struct RingCache *rings;
    int vanilla, depth;
} Placement;

typedef struct {
    Placement placement;
    Choice *choices;
    int count, weight;
    unsigned dims;
} StructureSet;

struct Structures {
    Structure *types;
    int count;
    StructureSet *sets;
    int setCount;
    int rings, budget;
    Structure *vanilla;
    Placement villages;
    BiomeSet monumentSurroundings;
    int modified[FEATURE_NUM], replaced[FEATURE_NUM];
    Placement *strongholds;
};

const char *dpSetName(int type);
int dpStructureType(const char *name, int *village);
int dpResolveTag(Builder *b, const char *name, BiomeSet *out, int *changed);
int dpStart(Builder *b, Start *start, const cJSON *def, int type, int variant);
int dpAccept(DataPack *dp, const Structure *s, int x, int z);
int dpPlacement(Builder *b, Placement *p, const cJSON *v, int depth);
int dpCandidate(DataPack *dp, Placement *p, int rx, int rz, Pos *at);
int dpNearby(DataPack *dp, Placement *p, int cx, int cz, int radius);
int dpRingNear(const DataPack *dp, Placement *p, int index, int x0, int z0, int x1, int z1);
int dpVanillaRings(Builder *b, Placement *p);
#endif
