#ifndef CUBIOMES_DATAPACK_INTERNAL_H_
#define CUBIOMES_DATAPACK_INTERNAL_H_

#include "../datapack.h"
#include "../finders.h"
#include "../features/jigsaw_surface.h"
#include "../loot/cjson/cJSON.h"
#include <stdint.h>
#include <string.h>

#define DP_ID 256
#define DP_MAX_RESOURCES 32768
#define DP_MAX_STRUCTURES 1024
#define DP_MAX_DEPTH 64

typedef enum {
    DP_REG_BIOME, DP_REG_BIOME_TAG, DP_REG_PRESET, DP_REG_DIMENSION, DP_REG_PARAMETERS, DP_REG_SETTINGS,
    DP_REG_DENSITY, DP_REG_NOISE, DP_REG_STRUCTURE, DP_REG_STRUCTURE_SET, DP_REG_POOL, DP_REG_TEMPLATE,
    DP_REG_COLORS, DP_REG_NREGISTRIES
} Registry;

typedef struct {
    Registry type;
    int order;
    const char *name;
    const cJSON *json;
    void *compiled;
    int busy;
} Resource;

typedef struct Memory Memory;
typedef struct Climate Climate;
typedef struct ClimateTree ClimateTree;
typedef struct Structures Structures;
typedef struct {
    uint64_t bits[4];
} BiomeSet;

static inline void insertBiome(BiomeSet *set, int id)
{
    if ((unsigned)id < 256)
        set->bits[id >> 6] |= UINT64_C(1) << (id & 63);
}

static inline int hasBiome(const BiomeSet *set, int id)
{
    return (unsigned)id < 256 && (set->bits[id >> 6] >> (id & 63) & 1);
}

typedef struct {
    ClimateTree *tree;
    Climate *climate;
    int fixed;  // none for multi_noise / vanilla
    BiomeSet possible;
} BiomeSource;

struct DataPack {
    int mc, ready;
    uint32_t flags, warnings;
    Memory *memory;
    Generator generator;
    JgSurface *surface;
    const char *biomes[256];
    uint32_t color[256];
    BiomeSource source[3]; // indexed by dimension + 1
    unsigned terrain; // mask of dimensions with modified heights
    Structures *structures;
};

// Build-only resources. No cJSON reference survives compilation.
typedef struct {
    DataPack *pack;
    Climate *climate;
    int dimension;
    Resource *resources;
    int count;
    size_t allocated;
    char *error;
    size_t errorSize;
    int failed;
} Builder;

static inline const cJSON *field(const cJSON *obj, const char *name)
{
    return cJSON_GetObjectItemCaseSensitive(obj, name);
}

static inline const char *string(const cJSON *value)
{
    return cJSON_GetStringValue(value);
}

static inline int equal(const char *s, const char *t)
{
    return s && t && strcmp(s, t) == 0;
}

// Compare a possibly unqualified ID with a vanilla path.
static inline int vanilla(const char *id, const char *path)
{
    if (id && !strncmp(id, "minecraft:", 10)) id += 10;
    return equal(id, path);
}

static inline int typeIs(const cJSON *obj, const char *type)
{
    return vanilla(string(field(obj, "type")), type);
}

int dpFail(Builder *b, const char *reason, const char *id);
void *dpAlloc(Builder *b, size_t count, size_t size);
int dpInt(const cJSON *value, int min, int max, int *out);
int dpNumber(const cJSON *value, double limit, double *out);
Resource *dpGet(const Builder *b, Registry type, const char *id);
int dpLast(const Builder *b, int i);
int dpBiomeId(const DataPack *dp, const char *name);
int dpBiomes(Builder *b, const cJSON *snapshot);
int dpClimate(Builder *b, int dim, const cJSON *settings);
int dpEndBiome(const DataPack *dp, int x, int y, int z);
void dpSeedClimate(DataPack *dp, uint64_t seed);
void dpSampleClimate(const DataPack *dp, int64_t np[6], int x, int y, int z);
int dpStructures(Builder *b);
int dpTag(Builder *b, const cJSON *biomes, BiomeSet *out);
int dpBounds(int x, int z);
int dpHeight(DataPack *dp, int x, int z);
#endif
