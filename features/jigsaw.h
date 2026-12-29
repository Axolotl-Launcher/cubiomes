#ifndef CUBIOMES_JIGSAW_H_
#define CUBIOMES_JIGSAW_H_

#include "../finders.h"

#ifdef __cplusplus
extern "C" {
#endif

/// Piece.type for village profession buildings. A smithy with a weaponsmith
/// chest can also be identified by the "chests/village/village_weaponsmith"
/// loot table. A building need not contain a chest or an employed villager.
enum JigsawProfession {
    JIGSAW_NONE, JIGSAW_ARMORER, JIGSAW_BUTCHER, JIGSAW_CARTOGRAPHER,
    JIGSAW_CLERIC, JIGSAW_FARMER, JIGSAW_FISHERMAN, JIGSAW_FLETCHER,
    JIGSAW_LEATHERWORKER, JIGSAW_LIBRARIAN, JIGSAW_MASON, JIGSAW_SHEPHERD,
    JIGSAW_TOOLSMITH, JIGSAW_WEAPONSMITH, JIGSAW_PROFESSION_COUNT
};

enum JigsawMarkerType {
    JIGSAW_CHEST, JIGSAW_BARREL, JIGSAW_DISPENSER, JIGSAW_DECORATED_POT,
    JIGSAW_VAULT, JIGSAW_OMINOUS_VAULT, JIGSAW_TRIAL_SPAWNER, JIGSAW_SPAWNER,
    JIGSAW_SUSPICIOUS_GRAVEL, JIGSAW_MOB, JIGSAW_TRAPPED_CHEST,
    JIGSAW_DIAMOND_BLOCK, JIGSAW_LAPIS_BLOCK, JIGSAW_TNT
};

STRUCT(JigsawItem) {
    const char *name;
    int count, slot;
};

/// Marker positions include Y. All referenced strings and fixed stacks have
/// static storage. Vault rewards depend on play and have no structure loot seed.
STRUCT(JigsawMarker) {
    Pos3 pos;
    int pieceIndex;
    int type;                   ///< JigsawMarkerType
    int chestIndex;             ///< index into Piece.lootSeeds etc., or -1
    const char *lootTable;      ///< container, brushable or vault reward table, or NULL
    const char *mob;            ///< spawner variant or caged mob, or NULL
    const JigsawItem *items;    ///< fixed contents, e.g. the city center apple
    int itemCount;
};

/// Zero-initialize before use. All fields are optional.
STRUCT(JigsawOptions) {
    /// Generator flags such as LARGE_BIOMES for the built-in surface sampler.
    int flags;
    /// Optional override for WORLD_SURFACE_WG (first free Y within
    /// the vanilla world height range, including the upper exclusive bound).
    int (*height)(void *data, int x, int z);
    /// Optional simulation of a placed feature, e.g. trees or sculk. Advance
    /// the chunk decoration stream and return nonzero if the result is exact.
    int (*advanceFeature)(void *data, const Piece *feature, RandomSource *rnd);
    void *data;
    JigsawMarker *markers;
    int markerCapacity;
    int markerCount;   ///< output, total for written pieces, even if buffer full
    int truncated;     ///< output, nonzero if more pieces would fit in the world
    /// Number of buildings per JigsawProfession in the written village pieces.
    int professions[JIGSAW_PROFESSION_COUNT];
};

/// Return nonzero if this container follows a terrain-dependent feature in
/// its chunk. In that case Piece.lootSeeds[slot] assumes no RNG consumption
/// by unsimulated features. Each bit of Piece.additionalData denotes one slot.
static inline int isJigsawLootSeedEstimated(const Piece *piece, int slot)
{
    return (unsigned)slot < 4 && (piece->additionalData & (1 << slot)) != 0;
}

/// For JIGSAW_SUSPICIOUS_GRAVEL only. Brushable blocks get positional
/// loot seeds and do not occupy any of the four Piece chest slots.
uint64_t getTrailRuinsLootSeed(Pos3 pos);

/// World-space integrity test for the watchtower_overgrown overlay. Apply
/// to non-air blocks after placing the ordinary outpost watchtower.
int isOutpostOvergrown(Pos3 pos);

/// Return the block position used for the jigsaw start biome test without
/// expanding the layout. Also supports Abandoned_Camp from MC_26_3.
/// X and Z identify a start chunk. Only the height
/// callback, its data and flags are used. Returns zero for invalid inputs.
int getJigsawStart(Pos3 *center, int stype, const StructureVariant *sv,
        int mc, uint64_t seed, int x, int z, JigsawOptions *options);

/// Predict a modern Village or Outpost (1.14+), Bastion (1.16.1+),
/// Ancient_City (1.19+), Trail_Ruins (1.20+) or Trial_Chambers (1.21+).
/// Coordinates are block positions as returned by
/// getStructurePos. As with getStructurePieces, check viability separately.
/// Village requires sv->biome from getVariant. Other structures allow NULL.
/// Returns the number written (at most n), or -1 on error. Grow n and retry
/// if options->truncated. Piece.pos is the template origin, both box ends are
/// inclusive. All table-backed containers use the existing Piece chest arrays.
int getJigsawPieces(Piece *list, int n, int stype, StructureSaltConfig ssconf,
        const StructureVariant *sv, int mc, uint64_t seed, int posX, int posZ,
        JigsawOptions *options);

#ifdef __cplusplus
}
#endif
#endif
