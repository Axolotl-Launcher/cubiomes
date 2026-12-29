#ifndef CUBIOMES_MONUMENT_H_
#define CUBIOMES_MONUMENT_H_

#include "../finders.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MonumentPieceType {
    MONUMENT_BUILDING, MONUMENT_ENTRY, MONUMENT_CORE,
    MONUMENT_DOUBLE_XY, MONUMENT_DOUBLE_YZ, MONUMENT_DOUBLE_Z,
    MONUMENT_DOUBLE_X, MONUMENT_DOUBLE_Y, MONUMENT_SPONGE,
    MONUMENT_SIMPLE, MONUMENT_WING, MONUMENT_PENTHOUSE
};

/// Openings are relative to the building. Back points from the entry into
/// the maze (+Z locally), right points along local +X.
enum MonumentOpening {
    MONUMENT_DOWN = 1, MONUMENT_UP = 2, MONUMENT_BACK = 4,
    MONUMENT_FRONT = 8, MONUMENT_LEFT = 16, MONUMENT_RIGHT = 32
};

enum {
    MONUMENT_GRID_SIZE = 75, // cell index = x + 5*z + 25*y
    MONUMENT_MAX_PIECES = 43 // shell + 46 cells - 7 merged in core + 3 annexes
};

STRUCT(MonumentCell) {
    int8_t pieceIndex;       ///< -1 if unused or omitted by the caller's limit
    uint8_t openings;        ///< bitwise OR of MonumentOpening
};

STRUCT(MonumentRoom) {
    int8_t cell;             ///< first occupied cell or -1 outside the maze
    uint8_t pillar;          ///< simple room center, bit (x-3) + 2*(z-3)
    /// Local X,Z in 1..6, bit (x-1) + 6*(z-1). Layers at local Y=2 and 3.
    uint64_t sponges[2];
};

STRUCT(MonumentLayout) {
    MonumentCell cells[MONUMENT_GRID_SIZE];
    MonumentRoom rooms[MONUMENT_MAX_PIECES]; ///< indexed by Piece index
    Pos3 gold;               ///< minimum corner of the 2x2x2 block cache
    Pos3 guardians[3];       ///< first wing, second wing, penthouse
    int spongeCount;         ///< total wet sponge blocks in emitted rooms
    int decorated;           ///< nonzero if sponge and pillar masks are available
    int truncated;
};

/// Convert coordinates within an individual monument piece to block positions.
Pos3 getMonumentPosition(const Piece *piece, int x, int y, int z);

/// Predict an ocean monument (Java 1.8+) from a start chunk in block coordinates.
/// Check viability separately. Returns the number written or -1 on error.
/// Piece 0 is the shell. Additional pieces follow the generator's child order.
/// Piece.rot is the orientation N,E,S,W and additionalData the room design.
/// Layout is optional. For sponge and pillar masks (1.13+) pass the decoration
/// salt returned by getStructureSaltConfig. Other data is independent of salt.
int getMonumentPieces(Piece *list, int n, StructureSaltConfig salt, int mc,
        uint64_t seed, int posX, int posZ, MonumentLayout *layout);

#ifdef __cplusplus
}
#endif
#endif
