#ifndef CUBIOMES_MANSION_H_
#define CUBIOMES_MANSION_H_

#include "jigsaw.h"

#ifdef __cplusplus
extern "C" {
#endif

/// Classification stored in Piece.type. Depth is the zero-based floor.
enum MansionPieceType {
    MANSION_EXTERIOR, MANSION_CORRIDOR, MANSION_PARTITION,
    MANSION_ROOM, MANSION_SECRET, MANSION_STAIRS
};

/// Apply this reflection about the template origin before rotating.
enum MansionMirror {
    MANSION_NO_MIRROR, MANSION_LEFT_RIGHT, MANSION_FRONT_BACK
};

static inline int getMansionMirror(const Piece *piece)
{
    return (piece->additionalData >> 4) & 3;
}

/// Check the four rotated foundation corners without generating any rooms.
/// This tests the terrain condition only, independently of biome eligibility.
int isViableMansionTerrain(const Generator *g, int posX, int posZ);

/// Predict a woodland mansion at the supplied start chunk (Java 1.11+).
/// Uses the same height override, markers and truncation contract as
/// getJigsawPieces. Check viability separately. Random chest seeds require
/// 1.13+. Earlier versions report their positions with chestIndex == -1.
int getMansionPieces(Piece *list, int n, StructureSaltConfig salt,
        int mc, uint64_t seed, int posX, int posZ, JigsawOptions *options);

/// Returns the enchantment ID of a fixed mansion stack, or NULL.
/// On success *level receives the enchantment level when supplied.
const char *getMansionEnchantment(const JigsawItem *item, int *level);

#ifdef __cplusplus
}
#endif
#endif
