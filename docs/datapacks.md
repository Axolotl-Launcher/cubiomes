# Data-driven seed maps

`datapack.h` adds a separate, seedable profile to the normal cubiomes APIs.
The profile owns its registry, noise samplers and placement caches. Creating
one leaves existing generators, structure configuration and layout APIs
unchanged. It predicts biome IDs and structure **starts**. It never launches
Minecraft, writes chunks or executes code from a mod.

## Minimal example

```c
#include "datapack.h"
#include <stdio.h>

int main(void)
{
    const char *json =
        "{\"packs\":[{"
        "\"data/demo/worldgen/biome/frost.json\":"
        "{\"effects\":{\"grass_color\":\"#76b6cd\"}},"
        "\"data/minecraft/dimension/overworld.json\":"
        "{\"generator\":{\"type\":\"minecraft:noise\","
        "\"settings\":\"minecraft:overworld\",\"biome_source\":"
        "{\"type\":\"minecraft:fixed\",\"biome\":\"demo:frost\"}}}"
        "}]}";
    char message[320];
    DataPack *pack = loadDataPack(MC_26_4, 0, json, message, sizeof(message));
    if (!pack) {
        fprintf(stderr, "%s\n", message);
        return 1;
    }
    applyDataPackSeed(pack, DIM_OVERWORLD, 12345);
    int id = getDataPackBiomeAt(pack, 1, 32, 64, -128);
    uint32_t color;
    const char *name = getDataPackBiomeName(pack, id, &color);
    if (name) printf("%s #%06x\n", name, (unsigned)color);
    freeDataPack(pack);
    return 0;
}
```

The example prints `demo:frost #76b6cd`. The snippets here show only fields
consumed by the seed map. Game data files still need to satisfy the game's
complete codecs.

## Resource selection

Before opening a template, get the directory name from
`getDataPackTemplateDirectory(mc)`. The snapshot compiler uses the same
rule. For each element of `overlays.entries` in `pack.mcmeta`, call
`isDataPackOverlayActive(release, entry)` on the parsed cJSON object.
A result of 1 selects that layer, 0 skips it and -1 rejects malformed
bounds. Validate the selected directory as a single path component in
the host. Overlay order is the declaration order after the base layer.

Pass a Java release code such as `12002` for 1.20.2 or `260400` for
26.4. This is distinct from the generator enum because 1.20.2 and
1.20.3 share a generator but use different pack formats. The selector
handles inclusive ranges and major/minor pairs. A one-element array
has the same meaning as a scalar. For an upper bound either form
includes every minor version of that major. Releases before 1.20.2
ignore overlays.

## Resource snapshot

The caller selects the active data packs and applicable overlays, reads
directories or archives, then supplies an array of resource dictionaries
under `packs`. Put the lowest priority first. Each key is a relative,
slash-separated pack path. Pass each JSON value as its decoded document. A host already using cJSON can pass a borrowed tree
to `compileDataPack`. Both loaders copy what they need. As with other cJSON
users, serialize calls to its text parser if using it in multiple threads.
Use one seeded profile per worker.

| Path below `data/<namespace>/` | Role |
| --- | --- |
| `worldgen/biome/<id>.json` | Register a name and optional grass or foliage color |
| `worldgen/biome_colors.json` in namespace `c` | Override map colors using RGB channels keyed by biome ID |
| `worldgen/world_preset/<id>.json`, `dimension/<id>.json` | Choose a dimension's noise generator and biome source |
| `worldgen/multi_noise_biome_source_parameter_list/<id>.json` | Resolve a named list or a vanilla preset |
| `worldgen/noise_settings/<id>.json`, `worldgen/density_function/<id>.json`, `worldgen/noise/<id>.json` | Compile the climate channels for each active dimension |
| `tags/worldgen/biome/<id>.json` | Merge nested biome tags, optional members and `replace` |
| `worldgen/structure_set/<id>.json`, `worldgen/structure/<id>.json` | Apply placement, weighted retries and biome filters |
| `worldgen/template_pool/<id>.json` | Select the weighted starting element |
| `structure/<id>.nbt` (`structures/` before 1.21) | Supply a decoded template summary as described below |

Other resources are ignored. The last definition of an ID wins. Map colors
merge by biome ID. For example, `{"demo:frost":{"r":118,"g":182,"b":205}}`
in `data/c/worldgen/biome_colors.json` selects `#76b6cd` for a registered
biome. Without a map color the sampler tries the grass color, then the
foliage color, then a stable color derived from the ID for a new biome. Tags
accumulate until a layer sets `replace` to true. The optional root `preset`
selects a world preset (default `minecraft:normal`, or
`minecraft:large_biomes` with `LARGE_BIOMES`). A dimension resource overrides
the preset. A saved world's optional root `dimensions` dictionary takes final
precedence. Its values have the same shape as dimension resources.

For templates, supply only `[sizeX, sizeY, sizeZ]` or an object such as
`{"size":[9,12,7],"jigsaws":{"demo:entry":[3,0,1]}}`. The names and local
positions come from the jigsaw block entities. Include the named anchors
when a structure specifies `start_jigsaw_name`. The library only needs
templates referenced by starting pools. It does not expand custom buildings.

## Queries and accuracy

- Java 1.18 and later can use `fixed` and explicit `multi_noise` biome sources.
  Registering a biome alone never inserts it into a vanilla distribution.
  Replacing a default named parameter list also affects its implicit
  dimension. Climate points support scalar and interval parameters and
  offset penalties.
  A bounding-box tree prunes distant entries. Equal distances prefer the
  first entry in the list. The game can pick a different tied point due to
  its traversal order and last-result cache. Upper bounds follow the 26.4
  change. Scale 1 uses block coordinates with 3D Voronoi access. Scale 4 uses
  quart coordinates, including Y.
- For map tiles, `sampleDataPackSlice` takes pixel X/Z, block Y and the
  number of blocks per pixel. For example, pixel X = −2 at step 4 samples
  block X = −6. Each pixel has the same ID as a scale 1 point query at its
  center. Fine tiles reuse neighboring quart samples with a cache local to
  that call.
- Climate sampling supports constants, noise and shifted noise,
  references, arithmetic, cache wrappers, gradients, ranges, clamps and
  nested splines. Named noise definitions use the same positional salts
  as the generator. Both the older `firstOctave` / `amplitudes` format
  and the 26.3+ `base_octave` / `octave_count` format are accepted.
  The latter supports `base_amplitude`, `amplitude_modifiers` and
  `normalize` (true, false or `"legacy"`), with up to 32 octaves.
  Both styles of density graphs work, including 26.3+ cache inputs,
  per-axis gradients, `slice`, Euclidean `distance_to_point`, `lerp`,
  `interval_select` and optional noise shifts. A slice uses a fresh cache.
  The compiler limits the expanded graph, including the work inside slices.
  The graph is evaluated for a fresh world. Blending
  with previously generated chunks is outside this model. Floating-point
  rounding can affect points on biome boundaries, even when a pack
  reproduces the vanilla noise router.
- The Overworld, Nether and End can each supply a separate noise router
  and a fixed or explicit multi-noise distribution. Without a custom router
  Nether multi-noise uses vanilla temperature and humidity. The standard
  End source samples erosion at each chunk center outside the main island.
  A replacement End multi-noise source samples all six channels at the
  requested position. Legacy noise settings support the built-in Nether
  noise bindings and End island function. Additional legacy noise bindings
  and extra dimensions are outside this model. Explicit Nether routers
  quantize climate coordinates to 1/10,000 before comparing points. The
  vanilla fast path in cubiomes compares raw floats, so a boundary point can
  have a different nearest biome or become a tie.
- Java 1.19 and later can query `random_spread` (linear and triangular) and
  `concentric_rings` sets. The engine checks frequency, exclusion zones and
  weighted retries before returning the winning structure. A structure ID
  filter never changes the draw. `getDataPackStarts` returns chunk origins
  in an inclusive block rectangle. Its count can exceed the output
  capacity. A negative result indicates invalid arguments or a query over
  the work limit. Split large requests into tiles.
- For vanilla structures on a seeded profile, pair `getDataPackStructurePos`
  with `isViableDataPackStructurePos` and keep the usual terrain checks.
  Both members of the Nether complex set can be candidates at the same
  location. The second call selects at most one winner and allows a retry
  when a tag change disqualifies the first draw. For Nether fossils, resolve
  the terrain position first and use `isViableDataPackFeatureBiome` with
  the biome at that exact position. Use `getDataPackStrongholds` for vanilla
  ring positions in a rectangle.
  Ring generation stops when the next ring cannot reach the rectangle.
  Before 1.19.3, the sampler saves the shared random stream and resumes
  it in order when a later query needs more rings. From 1.19.3 on, only
  candidates near the rectangle require a preferred-biome search.
  Overridden sets only appear in the data pack results. Nested tag changes propagate to
  vanilla structure tags. For example, replacing `#minecraft:is_beach`
  changes beached shipwrecks and buried treasure. For a specific ring
  index, use `getDataPackStronghold`. A zero result skips that individual
  position. Data pack IDs are local to the profile.
  Discard dependent caches, filters and selections when replacing a profile.
- Monuments check both the center biome and the 29-block surrounding
  area using `#minecraft:required_ocean_monument_surrounding`.
- Jigsaw starts resolve constant and uniform heights against the current
  dimension's inclusive noise bounds, including `above_bottom` and
  `below_top` anchors. They support rotated single and
  legacy single templates, empty elements, named anchors and Overworld
  `WORLD_SURFACE_WG` projection. Known vanilla pools use the versioned
  jigsaw tables. Profiles also resolve the 26.3+ abandoned camp tent
  variants and replacements of either start pools or individual templates.
  A template-only replacement preserves the original pool order and weights.
  Custom terrain, ocean-floor projection, unrecognized
  templates, duplicate named anchors and non-jigsaw generation checks may
  move or invalidate a start. Variant-specific vanilla terrain tests,
  feature decoration, loot and spawn calculations retain their vanilla scope.

Check `getDataPackWarnings` after compilation. `DP_TERRAIN` keeps vanilla
heights when terrain settings change. `DP_START` indicates estimated anchors.
Use `isDataPackStructureEstimated` for individual data pack entries.
`DP_PLACEMENT` indicates skipped sets. If a structure or height provider
requires a custom runtime codec, the whole weighted set is skipped. Removing
only one candidate would change the remaining draws. Other independent sets
remain available. `DP_BIOME_TAG` reports
unavailable required members. `DP_DIMENSION` and `DP_INACTIVE` report extra
dimensions and unplaced biome definitions. An unsupported active climate
graph, invalid weights or a circular reference fails compilation with a
diagnostic. The host can keep the previous profile.

The text loader accepts up to 16 MiB of JSON, 256 layers, 32,768 resources,
255-byte identifiers, 32,768 points per distribution, 512 sets, 1,024
structure IDs and 256 weighted entries per set. Custom biome IDs use
unoccupied slots in the original 256-color palette. Exhaustion is an error.
No numeric custom ID is stable across snapshots. Use the namespaced ID in
stored data.
