# Updating jigsaw metadata

A normal CMake build uses the checked-in C data. Regeneration requires Python
3.10 or newer, `nbtlib==2.0.4`, and a local Java Edition server jar for each
entry in `VERSIONS` in [generate.py](generate.py) and `EARLY` in
[mansion.py](mansion.py). Use `1.11.2.jar`, `1.12.2.jar`, `1.13.2.jar`
and `1.14.4.jar` through `26.4.jar` as listed there. Both bundled server
jars and extracted inner jars work.

From the repository root, run

```sh
python3 -m venv /tmp/cubiomes-jigsaw
/tmp/cubiomes-jigsaw/bin/python -m pip install nbtlib==2.0.4
/tmp/cubiomes-jigsaw/bin/python -B tools/jigsaw/generate.py /path/to/local/jars
git diff --stat
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Keep jars and extracted resources outside the repository. The generator
records dimensions, oriented connectors, pool weights, marker coordinates,
fixed stacks and loot parameters. For trail ruins it retains the processor
input count and the indices and offsets of gravel candidates. Check the
gravel tag, decay rules and caps when updating the processor lists. For
outposts check the overgrown tower integrity and cage entity positions.
For woodland mansions, check the room pools, template names, positions
of empty storage chests and fixed items, and the enchantments on axes.
The generator discards the template block arrays.
Identical records share storage across versions.

| Generated file | Consumer |
| --- | --- |
| `features/jigsaw_data.inc` | Versioned lookup tables in `features/jigsaw.c` |
| `features/mansion_data.inc` | Bounds, points of interest and fixed loot in `features/mansion.c` |
| `loot/jigsaw_loot_data.inc` | Pool and entry ranges in `loot/jigsaw_loot.c` |
| `loot/jigsaw_items.h` | Additional global item IDs and names in `loot/items.h` and `loot/items.c` |

## Following xpple/cubiomes

1. Bring in upstream changes on a separate integration branch and build the
   unchanged fixtures first. Check the `MCVersion` aliases, `Piece`, terrain
   APIs, loot functions and `LootTableContext`. The extension keeps state
   in its own files and uses the existing piece and loot layouts.
2. If upstream adds an item, regenerate to drop its duplicate extension ID.
   If it adds a loot table, prefer the upstream registration after checking
   rolls against the fixtures. Remove the corresponding definition from
   `Loot.add`. Review the bridge override for 1.21+ in `loot/loot_tables.c`.
3. For a new release, append the jar version to `VERSIONS`. Check the initial
   pool and anchor, depth, radius, priority and alias rules, vertical limits,
   registry order in `getStructureSaltConfig`, and enchantment order in
   `loot.py`. Regenerate and inspect the small version index as well as the
   changed records. Release data alone cannot capture new placement rules.
4. Compare an ordered piece list for each family against the Java generator.
   The fixtures in [test_jigsaw.c](../../tests/test_jigsaw.c) use chunk
   coordinates. They hash the template path, rotation, origin and inclusive
   bounds in placement order. For the marker tests also compare template
   positions and the per-chunk random stream. For loot compare unshuffled
   rolls including enchantments. Keep fixtures for previous versions.
5. Pin the tested commit in the consuming application. Rebuild both native
   code and bindings. Regenerate or update the consumer's revision check
   when it pins a shared library.

The early releases hardcode pool definitions. Up to 1.19.2, the exporter uses
the matching 1.19.4 pool definitions and each release's own template records,
omitting camel pools and allay cages where absent. The 1.16.1 bastion start selection and
the old weighted shuffle are handled in the C implementation. Experimental
1.20.6 trial chambers are outside the version range.
