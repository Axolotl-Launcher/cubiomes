# Ocean monuments

Use [`getMonumentPieces`](../features/monument.h) for the room graph and
decoration details or `getStructurePieces` for just the room bounds. Both
expect block coordinates in the start chunk. Check biome eligibility
separately. Java 1.8–1.12 use a different building offset from 1.13+.

```c
#include "features/monument.h"

int locate(Piece pieces[MONUMENT_MAX_PIECES], MonumentLayout *layout,
           int mc, uint64_t seed, Pos start)
{
    StructureSaltConfig salt = {0};
    if (mc >= MC_1_13 && !getStructureSaltConfig(Monument, mc, -1, &salt))
        return -1;
    return getMonumentPieces(pieces, MONUMENT_MAX_PIECES, salt, mc,
                             seed, start.x, start.z, layout);
}
```

Piece 0 describes the full 58 × 23 × 58 building. The remaining pieces are
the entrance, core, fitted rooms, two wings and penthouse in placement order.
Use `Piece.type` to distinguish room types. `additionalData` is the design
number for simple rooms and wings. The box limits are inclusive. In earlier
releases the direction convention still matches `rotPos` in `features/piece.h`.
Use `getMonumentPosition(piece, x, y, z)` for the world position of a block
expressed in that piece's local axes.

The 46 active cells occupy a sparse 5 × 3 × 5 grid. Cell `i = x + 5*z + 25*y`
begins at building-local `(9+8*x, 4*y, 22+8*z)`. The `pieceIndex` in
`layout->cells[i]` maps that cell back to a room, or is -1 for an absent
cell. Several cells can belong to one room. Openings record the original
maze before internal walls disappear in merged rooms. The back direction
advances by five cells and up advances by 25. The two wing entrances lead
out through the front of cells 25 and 29. The penthouse is above cell 52.

The minimum world coordinate of the eight gold blocks is `layout->gold`.
The three `guardians` entries are block positions for the two wings and
penthouse. They describe initial generation and do not track mob movement.
Use a complete piece buffer to obtain all three.

Rooms of type `MONUMENT_SPONGE` are available from 1.8, including buildings
with no such rooms. For 1.13+, `layout->decorated` is true and the two bit
masks in `layout->rooms[pieceIndex].sponges` give the wet sponge blocks.
Bit `k` of layer `i` selects local `(1+k%6, 2+i, 1+k/6)`. Each intersected
chunk uses its own decoration stream. Simple room pillars can also cross
chunk boundaries. The four bits in `pillar` describe the central columns,
in increasing local X then Z order. Use the decoration salt for the target
release, including when the monument itself has no chest loot.

The API models the room layout, without generating the surrounding ocean,
seafloor supports, later carving or interaction with other structures.
The [tests](../tests/test_monument.c) check all four orientations, legacy
offsets, ordered rooms, cell openings, decoration and buffer limits.
