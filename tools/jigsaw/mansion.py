"""Woodland mansion bounds, points of interest and fixed stacks from server jars."""

import gzip
import io
import json

EARLY = ("1.11.2", "1.12.2", "1.13.2")
MOBS = {"Warrior": "vindicator", "Mage": "evoker", "Group of Allays": "allay"}
RESOURCES = {"diamond_block", "lapis_block", "tnt"}
LEGACY_ITEMS = {("red_flower", 2): "allium", ("sapling", 5): "dark_oak_sapling"}


def stack(item):
    name = item["id"].removeprefix("minecraft:")
    name = LEGACY_ITEMS.get((name, item.get("Damage")), name)
    if name == "iron_axe":
        tag = item.get("tag", {})
        old = tag.get("ench", tag.get("Enchantments"))
        modern = item.get("components", {}).get("minecraft:enchantments", {})
        if old:
            assert old[0]["id"] in (32, "minecraft:efficiency") and old[0]["lvl"] == 1
        else:
            assert modern.get("levels", modern)["minecraft:efficiency"] == 1
    return (name, item.get("count", item.get("Count")), item["Slot"])


def facts(data):
    import nbtlib
    base = nbtlib.File.parse(io.BytesIO(gzip.decompress(data))).unpack()
    palette = base.get("palette") or base["palettes"][0]
    markers = []
    for block in base["blocks"]:
        state = palette[block["state"]]
        kind = state.get("Name", state.get("id")).removeprefix("minecraft:")
        nbt = block.get("nbt", {})
        mob, items = None, ()
        if kind == "structure_block":
            value = nbt["metadata"]
            if value.startswith("Chest"):
                kind = "chest"
            else:
                kind, mob = "mob", MOBS[value]
        elif kind in ("mob_spawner", "spawner"):
            spawn = nbt["SpawnData"]
            # Early spawners store "Spider". Expose the same path in every release.
            mob = spawn.get("entity", spawn)["id"].removeprefix("minecraft:").lower()
            kind = "spawner"
        elif kind in ("chest", "trapped_chest"):
            assert not nbt.get("LootTable")
            items = tuple(map(stack, nbt.get("Items", ())))
            # Empty storage chests still consume a decoration draw.
            if "nbt" not in block:
                continue
            if not items:
                kind = "empty"
        elif kind not in RESOURCES:
            continue
        markers.append((*block["pos"], kind, mob, items))
    # Template block entities precede DATA markers in the decoration stream.
    markers.sort(key=lambda m: m[3] == "chest" and not m[5])
    assert sum(m[3] == "chest" and not m[5] for m in markers) <= 4
    return (*base["size"], tuple(markers))


def generate(directory, versions, tables, server_jar, out):
    cache, templates, names, changes = {}, {}, [], []
    markers, items = [], []
    for version in (*EARLY, *versions):
        data = {}
        with server_jar(directory, version) as jar:
            for name in sorted(jar.namelist()):
                if (name in ("data/minecraft/loot_tables/chests/woodland_mansion.json",
                             "data/minecraft/loot_table/chests/woodland_mansion.json")
                        and version not in EARLY[:2]):
                    table = json.loads(jar.read(name))
                    for pool in table["pools"]:
                        for entry in pool["entries"]:
                            if entry["type"] in ("item", "empty"):
                                entry["type"] = "minecraft:" + entry["type"]
                    tables.add(version, {"chests/woodland_mansion": table})
                if (not name.endswith(".nbt") or "/datapacks/" in name
                        or name.split("/")[-2] not in ("woodland_mansion", "mansion")):
                    continue
                info = jar.getinfo(name)
                key = info.CRC, info.file_size
                if key not in cache:
                    cache[key] = facts(jar.read(name))
                label = name.split("/")[-1][:-4]
                if label in ("carpet_south", "carpet_west", "indoors_door", "indoors_wall"):
                    label += "_1"  # normalize the pre-1.13 names
                data[label] = cache[key]
        if not names:
            names = sorted(data)
        assert sorted(data) == names and len(names) == 73, version
        row = []
        for name in names:
            x, y, z, points = data[name]
            key = (name, x, y, z, points)
            if key not in templates:
                templates[key] = len(templates), len(markers)
                for px, py, pz, kind, mob, stacks in points:
                    tag = "M_EMPTY" if kind == "empty" else "JIGSAW_" + kind.upper()
                    spec = json.dumps(mob) if mob else "NULL"
                    markers.append(f"{{{px}, {py}, {pz}, {tag}, {spec}, {len(items)}, {len(stacks)}}}")
                    items.extend(stacks)
            row.append(templates[key][0])
        if not changes or row != changes[-1][1]:
            changes.append((version, row))

    assert len(templates) < 256 and len(markers) < 65536 and len(items) < 65536
    print("// Generated by tools/jigsaw/generate.py. Placement metadata only.", file=out)
    print("enum {", file=out)
    for name in names:
        print("    MT_" + name.upper() + ",", file=out)
    print("    MT_COUNT\n};\n", file=out)
    print("static const JigsawItem mItems[] = {", file=out)
    for name, count, slot in items:
        print(f'    {{"{name}", {count}, {slot}}},', file=out)
    print("};\n\nstatic const MMarker mMarkers[] = {", file=out)
    for record in markers:
        print("    " + record + ",", file=out)
    print("};\n\nstatic const MTemplate mTemplates[] = {", file=out)
    for (name, x, y, z, points), (_, first) in templates.items():
        print(f'    {{"woodland_mansion/{name}", {x}, {y}, {z}, {first}, {len(points)}}},', file=out)
    print("};\n\nstatic const struct { int mc; uint8_t map[MT_COUNT]; } mVersions[] = {", file=out)
    for version, row in reversed(changes):
        print("    {MC_" + version.replace(".", "_") + ", {", file=out)
        for i in range(0, len(names), 15):
            print("        " + ", ".join(map(str, row[i:i + 15])) + ",", file=out)
        print("    }},", file=out)
    print("};", file=out)
