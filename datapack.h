#ifndef CUBIOMES_DATAPACK_H_
#define CUBIOMES_DATAPACK_H_

#include "finders.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct DataPack DataPack;
struct cJSON;

enum DataPackWarnings {
    DP_TERRAIN = 1,       ///< Modified terrain, vanilla surface heights.
    DP_START = 2,         ///< Some start pieces use an estimated biome anchor.
    DP_PLACEMENT = 4,     ///< Sets with unsupported placement or runtime codecs were skipped.
    DP_BIOME_TAG = 8,     ///< Unavailable required tag or biome members.
    DP_DIMENSION = 16,    ///< Additional dimensions are not mapped.
    DP_INACTIVE = 32,     ///< A biome definition has no active distribution.
};

typedef struct DataPackStart {
    int x, z;             ///< Start chunk origin in block coordinates.
    int structure;        ///< Index into the profile's structure registry.
} DataPackStart;

/// Template directory name without a trailing slash for an MCVersion.
/// Returns a static string, or NULL for an unsupported generator.
const char *getDataPackTemplateDirectory(int mc);

/// Test one pack.mcmeta overlays.entries element before reading its files.
/// The Java release code is major*10000 + minor*100 + patch, not MCVersion.
/// Returns 1 for active, 0 for inactive and -1 for malformed bounds.
/// Never opens a path. The host must validate the directory separately.
int isDataPackOverlayActive(int release, const struct cJSON *entry);

/// Compile an ordered resource snapshot for Java 1.18+ (structures 1.19+).
/// See docs/datapacks.md for the format. The input may be released on return.
/// On failure returns NULL and writes a diagnostic if errorSize is nonzero.
/// As with Generator, use separate instances for concurrent queries.
DataPack *loadDataPack(int mc, uint32_t flags, const char *json,
        char *error, size_t errorSize);
/// Same contract for hosts with an already parsed cJSON tree.
DataPack *compileDataPack(int mc, uint32_t flags, const struct cJSON *snapshot,
        char *error, size_t errorSize);
void freeDataPack(DataPack *pack);
unsigned getDataPackWarnings(const DataPack *pack);

/// IDs are local to the snapshot. Unchanged vanilla IDs retain their values.
/// A non-NULL name for a palette slot (0..255) denotes a custom definition.
/// Color is optional and receives 0xRRGGBB. Names are owned by the profile.
const char *getDataPackBiomeName(const DataPack *pack, int id, uint32_t *color);
/// Mask of dimensions where this ID can occur (1 << (dim + 1)).
unsigned getDataPackBiomeDims(const DataPack *pack, int id);
int getDataPackStructureCount(const DataPack *pack);
const char *getDataPackStructureName(const DataPack *pack, int index);
/// A bit for each possible dimension, using 1 << (dim + 1).
unsigned getDataPackStructureDims(const DataPack *pack, int index);
/// Nonzero if placement uses an estimated start or a vanilla heightmap
/// for a dimension whose terrain has been customized.
int isDataPackStructureEstimated(const DataPack *pack, int index);
/// Returns nonzero if this dimension's distribution or climate has changed.
int hasDataPackBiomeSource(const DataPack *pack, int dim);

/// Select dimension and seed before sampling. Returns zero for invalid input.
int applyDataPackSeed(DataPack *pack, int dim, uint64_t seed);
/// As in getBiomeAt, scale 4 uses quart coordinates, scale 1 uses blocks.
/// Returns none on error. Structure placement always uses the quart sampler.
int getDataPackBiomeAt(const DataPack *pack, int scale, int x, int y, int z);

/// Sample a horizontal map into sx * sz row-major biome IDs. X and Z are
/// pixel coordinates, step is blocks per pixel and Y is a block height.
/// Each pixel samples its center block with 3D Voronoi access at every scale.
/// Returns nonzero on success. No caller or profile cache is required.
int sampleDataPackSlice(const DataPack *pack, int *out, int x, int y, int z,
        int sx, int sz, int step);

/// Query an inclusive block rectangle. Use -1 to include every structure.
/// Returns the number of starts (possibly more than capacity) or -1 on error.
int getDataPackStarts(DataPack *pack, int x0, int z0, int x1, int z1,
        int structure, DataPackStart *out, int capacity);
/// Return a vanilla stronghold stair position, adjusting for preferred biome tags.
/// Iterate indices 0..127. A zero result may be an individual biome rejection.
int getDataPackStronghold(DataPack *pack, int index, int *x, int *z);
/// As above, for an inclusive block rectangle. Returns a count like
/// getDataPackStarts, avoiding unrelated biome searches on Java 1.19.3+.
int getDataPackStrongholds(DataPack *pack, int x0, int z0, int x1, int z1,
        Pos *out, int capacity);
/// Like getStructurePos for a seeded profile. Suppresses replaced vanilla
/// sets and retains both possible Nether complex candidates for a retry.
int getDataPackStructurePos(const DataPack *pack, int structureType, int regionX,
        int regionZ, Pos *out);
/// For candidates returned by getDataPackStructurePos. Applies the active
/// biome source and tags, including weighted Nether complex selection.
int isViableDataPackStructurePos(DataPack *pack, int structureType, int x, int z);
/// Check a vanilla feature at an already sampled biome. Use this for
/// terrain-dependent positions such as the actual Nether fossil anchor.
int isViableDataPackFeatureBiome(const DataPack *pack, int structureType, int biome);

#ifdef __cplusplus
}
#endif
#endif
