# Predicting jigsaw structures

Use [features/jigsaw.h](../features/jigsaw.h) for Java Edition structure layouts,
containers and points of interest. The library uses compiled placement and loot
metadata. Map viewers can supply their own block resources for rendering.

| Structure | First supported version enum | Results |
| --- | --- | --- |
| `Village` | `MC_1_14_4` | Five styles, abandoned villages, streets, buildings, profession counts, 16 chest tables |
| `Outpost` | `MC_1_14_4` | Tower, chest, tents, cages, logs, targets and occupied cage markers |
| `Bastion` | `MC_1_16_1` | Housing units, hoglin stables, treasure rooms, bridges, all four chest tables, magma cube spawners |
| `Ancient_City` | `MC_1_19_2` | Anchored center, walls, paths, buildings, regular and ice box loot, fixed items |
| `Trail_Ruins` | `MC_1_20_6` | Tower, roads, rooms, decorations and both archaeology tables |
| `Trial_Chambers` | `MC_1_21_1` | Rooms, corridors, spawners, both vault types, chests, barrels, dispensers and decorated pots |

## Example

This program checks a village in region (0, 1), counts weaponsmith buildings
and prints the rolls for its containers. Use block coordinates for the start
and pass the full 64-bit world seed.

```c
#include <stdio.h>
#include "features/jigsaw.h"
#include "loot/loot_tables.h"

int main(void)
{
    const int mc = MC_26_4;
    const uint64_t seed = 12345;
    Generator g;
    setupGenerator(&g, mc, 0);
    applySeed(&g, DIM_OVERWORLD, seed);

    Pos pos;
    if (!getStructurePos(Village, mc, seed, 0, 1, &pos))
        return 1;
    int biome = isViableStructurePos(Village, &g, pos.x, pos.z, 0);
    StructureVariant sv;
    StructureSaltConfig salt;
    if (!biome || !getVariant(&sv, Village, mc, seed, pos.x, pos.z, biome)
            || !getStructureSaltConfig(Village, mc, sv.biome, &salt))
        return 1;

    static Piece pieces[1024];
    static JigsawMarker markers[512];
    JigsawOptions out = {.flags = g.flags, .markers = markers, .markerCapacity = 512};
    int n = getJigsawPieces(pieces, 1024, Village, salt, &sv, mc, seed,
                            pos.x, pos.z, &out);
    if (n < 0 || out.truncated || out.markerCount > out.markerCapacity)
        return 1;
    printf("%d pieces, %d weaponsmith buildings, %d markers\n",
           n, out.professions[JIGSAW_WEAPONSMITH], out.markerCount);
    for (int i = 0; i < out.markerCount; i++) {
        JigsawMarker m = markers[i];
        Piece *p = &pieces[m.pieceIndex];
        int slot = m.chestIndex;
        if (slot < 0)
            continue;
        printf("(%d, %d, %d) %s%s\n", m.pos.x, m.pos.y, m.pos.z, m.lootTable,
               isJigsawLootSeedEstimated(p, slot) ? " (estimated)" : "");
        const LootTableContext *ctx;
        if (!init_loot_table_name(&ctx, m.lootTable, mc))
            return 1;
        LootTableState state = {0};
        set_loot_prng_type(&state, JAVA_RANDOM);
        set_loot_seed(&state, p->lootSeeds[slot]);
        generate_loot(ctx, &state);
        for (int j = 0; j < state.generated_item_count; j++) {
            ItemStack stack = state.generated_items[j];
            printf("  %d %s\n", stack.count, get_item_name(ctx, stack.item));
        }
    }
    return 0;
}
```

## Reading the results

- Query a start from `getStructurePos` and check viability separately. The
  layout call accepts any block in the starting chunk. It can also run on
  arbitrary chunks for analysis. Villages require a valid `sv->biome`. Use
  the village style returned by `isViableStructurePos` since the biome at the
  chunk corner can differ. The other types accept a null variant.
- Zero-initialize `JigsawOptions`. A negative return indicates an error.
  If `truncated` is set, increase the piece capacity and retry. If
  `markerCount` exceeds `markerCapacity`, increase the marker buffer and
  retry. The marker total and profession counts describe the written pieces.
  A null marker buffer allows a count-only pass. The example sizes are
  initial capacities that callers can grow.
- `Piece.pos` is the rotated template's origin. `bb0` and `bb1` are inclusive
  collision bounds and can include reserved space. `rot` is a clockwise
  quarter-turn count. `name` is a path without the Minecraft namespace.
  Entries beginning with `feature/` are placed features. A composite element
  uses the first layer's name and includes markers from all layers. For the
  ancient city camp, render `camp_1`, `camp_2` and `camp_3` at the same origin.
- `Piece.type` classifies village buildings by template. Count
  `JIGSAW_WEAPONSMITH`, `JIGSAW_TOOLSMITH` and `JIGSAW_ARMORER` separately.
  Occupied jobs and loot chests can differ from building counts.
- `JigsawMarker.pos` includes Y. `pieceIndex` identifies the parent piece.
  When `chestIndex >= 0`, it indexes that piece's chest arrays, including
  table-backed barrels, dispensers and pots. Fixed contents use `items`
  and `itemCount`. Vault markers expose the reward table name. The actual
  reward depends on gameplay. Spawners expose a mob variant such as
  `bogged` or `baby_zombie`.
- Outposts use invisible base and feature plates to align the tower and
  surrounding structures. Keep their indices when hiding plates in a viewer.
  One `JIGSAW_MOB` marker identifies each occupied cage. An allay marker
  denotes the cage, regardless of how many allays share that block. The
  watchtower and its overgrown layer yield a single chest with the final seed.
  To render the overlay, test each candidate block's world position with
  `isOutpostOvergrown`. Only the selected non-air blocks replace the base.
- Trail ruins can have more than four brushable blocks per piece. Look for
  `JIGSAW_SUSPICIOUS_GRAVEL` markers, with `chestIndex == -1`. Pass
  `m.lootTable` to `init_loot_table_name` and `getTrailRuinsLootSeed(m.pos)`
  to `set_loot_seed` with `JAVA_RANDOM`. Placement includes the gravel-to-dirt
  rules and both capped replacement passes. The markers describe the blocks
  before falling, other world updates or brushing.
- The ordinary `getStructurePieces` API also generates all six layouts.
  For bastions and outposts, passing a variant preserves the guaranteed-chest
  result at every buffer size. Pass `NULL` for the variant or call
  `getJigsawPieces` to request the layout, including a one-piece prefix.
  Use `getVillagePieces` for pre-1.14 villages.

## Checking a start

Use `isViableStructurePos` before displaying a trail ruins marker.
It tests the rotated tower center at `WORLD_SURFACE_WG - 15`. The center can
land in a different chunk or a cave biome. On Java 26.4, seed 12345, the
candidate at (608, 32) falls in lush caves at (610, 79, 30) and is rejected.
The start at (1328, 336) passes. Keep the chunk origin as the marker position.

`getJigsawStart` returns the biome test position without expanding the piece
graph or computing loot. It accepts the same variant, generator flags and
optional height callback as the layout API. Its success describes a candidate
and does not certify biome eligibility.

For abandoned camps in 26.3 and later, `getJigsawStart` projects the rotated
tent center onto `WORLD_SURFACE_WG`. A nonzero `isViableStructurePos` result
for this structure gives the biome to pass to `getVariant`. For seed 12345,
the camp at (2976, −1152) starts in forest at (2973, 70, −1155), even though
the chunk origin is in taiga. Use `getAbandonedCampPieces` for camp loot.

Projected starts and mansion foundations reuse one terrain sampler per
thread (about 290 KiB on x86-64). Changing the version, generator flags or
seed resets the sampler, including cached columns and aquifers. A supplied
height callback bypasses it.

## Accuracy and cost

The prediction covers vanilla piece placement and template markers. Terrain
processors, later block changes, custom data packs, overlapping structures
and player interactions can change what survives in the world. Villages,
outposts and trail ruins sample the default world or `LARGE_BIOMES`. To use a
cached or custom height map, set `height` to return the first free Y for
`WORLD_SURFACE_WG`. Heights also affect positional loot in trail ruins and
the outpost tower's overgrown layer.

Each chunk has its own decoration stream. When a feature such as a tree or a
sculk patch precedes a container, the default calculation skips its unknown
random draws. Check `isJigsawLootSeedEstimated` before presenting that seed.
A host with world state can advance the supplied random source in
`advanceFeature` and return nonzero to certify that feature. An earlier
unresolved feature keeps the rest of its chunk marked as estimated.

Loot uses the existing `LootTableContext` and per-query `LootTableState`.
Rolls are in generation order before inventory splitting and shuffling.
Initialize shared built-in tables before using them from worker threads.
Use separate output buffers and state per query. The library owns the strings,
fixed stacks and built-in tables.

See [metadata maintenance](../tools/jigsaw/README.md) for version updates
and [layout tests](../tests/test_jigsaw.c) for regression examples.
