# Woodland mansions

Use `getStructurePieces` for a list of templates or
[`getMansionPieces`](../features/mansion.h) for points of interest, a
height callback or a large-biome world. Both accept a **block position
in the start chunk**, not the location of the entrance. Check
`isViableStructurePos` and `isViableStructureTerrain` separately.

```c
#include "features/mansion.h"

int rooms(Piece *pieces, int capacity, JigsawMarker *markers, int limit,
          int mc, uint64_t seed, Pos start, int flags)
{
    StructureSaltConfig salt = {0};
    if (mc >= MC_1_13 && !getStructureSaltConfig(Mansion, mc, -1, &salt))
        return -1;
    JigsawOptions out = {.flags = flags, .markers = markers, .markerCapacity = limit};
    int n = getMansionPieces(pieces, capacity, salt, mc, seed, start.x, start.z, &out);
    if (n < 0 || out.truncated || out.markerCount > limit)
        return -1; // invalid call or insufficient space, retry with larger buffers
    return out.markerCount;
}
```

Mansions have hundreds of pieces. The list follows placement order, including
the entrance, facade, roof, carpets, partitions and rooms. `Piece.depth`
gives the zero-based floor and `Piece.type` gives the category, including
`MANSION_SECRET` and `MANSION_STAIRS`. A mansion can lack a third floor.
The name uses the common `woodland_mansion/` prefix even on legacy versions.

For a local point, negate Z for `MANSION_LEFT_RIGHT` or X for
`MANSION_FRONT_BACK` as returned by `getMansionMirror`. Then rotate by
`Piece.rot` clockwise quarter turns around Y and add `Piece.pos`. Both
ends of the resulting axis-aligned box are inclusive. Markers are already
in world coordinates and index the corresponding piece directly.

- Use `marker.chestIndex >= 0` to look up the chest seed and table on
  the piece (1.13+). Earlier versions include the position and table only.
- Fixed chests and trapped chests have item stacks with slots. Use
  `getMansionEnchantment` on those stacks to read the enchanted axe.
  Empty storage chests advance decoration state but do not produce loot rows.
- The mob field uses lowercase paths for spawn markers and spawners,
  including the legacy spider spawner. A group of allays
  has one marker regardless of the number of entities. Other markers locate
  diamond blocks, lapis blocks and TNT.

The built-in height sampler uses the four rotated foundation columns.
Pass `JigsawOptions.height` to supply first-free heights from another
generator, especially for legacy terrain or customized worlds. These are
predictions before interaction with other structures and later features.
The [metadata generator](../tools/jigsaw/README.md) extracts bounds,
fixed stacks and marker offsets. Floor planning and orientation are
independent of that data.
