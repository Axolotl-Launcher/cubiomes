#!/usr/bin/env python3
"""Compile the placement facts used by features/jigsaw.c from local server jars.

Regeneration is optional. No jars, template block arrays, or NBT parser are
needed by the library. Run with Python 3.10+ and nbtlib 2.0.4.
"""

import argparse
from collections import defaultdict
import gzip
import io
import json
from pathlib import Path
from zipfile import ZipFile

from loot import Loot
import mansion

ROOT = Path(__file__).resolve().parents[2]
FAMILIES = ("ancient_city", "bastion", "trial_chambers", "village",
            "pillager_outpost", "trail_ruins")
VERSIONS = (
    "1.14.4", "1.15.2", "1.16.1", "1.16.5", "1.17.1", "1.18.2",
    "1.19.2", "1.19.4", "1.20.6", "1.21.1", "1.21.3", "1.21.4",
    "1.21.5", "1.21.6", "1.21.9", "1.21.11", "26.1", "26.2", "26.3", "26.4",
)
DIRECTIONS = ("north", "east", "south", "west", "down", "up")
TRIAL_ROLES = {
    "ranged": ("skeleton", "stray", "poison_skeleton"),
    "slow_ranged": ("skeleton", "stray", "poison_skeleton"),
    "melee": ("zombie", "husk", "spider"),
    "small_melee": ("slime", "cave_spider", "silverfish", "baby_zombie"),
}
STARTS = {
    "BASTION": "bastion/starts",
    "CITY": "ancient_city/city_center",
    "TRIAL": "trial_chambers/chamber/end",
    "OUTPOST": "pillager_outpost/base_plates",
    "TRAIL": "trail_ruins/tower",
    **{biome.upper(): f"village/{biome}/town_centers"
       for biome in ("plains", "desert", "savanna", "snowy", "taiga")},
}
JOBS = {
    "armorer": "ARMORER", "butcher": "BUTCHER", "cartographer": "CARTOGRAPHER",
    "temple": "CLERIC", "farm": "FARMER", "fisher": "FISHERMAN",
    "fletcher": "FLETCHER", "tannery": "LEATHERWORKER", "library": "LIBRARIAN",
    "mason": "MASON", "shepherd": "SHEPHERD", "tool_smith": "TOOLSMITH",
    "weapon_smith": "WEAPONSMITH", "weaponsmith": "WEAPONSMITH",
}


def mc(version):
    return "MC_" + version.replace(".", "_")


def path(name):
    return str(name).removeprefix("minecraft:")


def server_jar(directory, version):
    jar = ZipFile(directory / (version + ".jar"))
    if "META-INF/versions.list" in jar.namelist():
        data, = [n for n in jar.namelist() if n.startswith("META-INF/versions/")
                 and n.endswith(".jar")]
        with jar:
            return ZipFile(io.BytesIO(jar.read(data)))
    return jar


def template(data, family):
    import nbtlib
    base = nbtlib.File.parse(io.BytesIO(gzip.decompress(data)))
    palette = base.get("palette") or base["palettes"][0]
    blocks = []
    gravel = []
    for index, block in enumerate(base["blocks"]):
        # The two capped processors shuffle all block indices, then visit
        # surviving gravel in that order. Jigsaws are already replaced.
        if family == "trail_ruins":
            state = palette[block["state"]]
            kind = path(state.get("Name", state.get("id")))
            if kind == "jigsaw":
                kind = path(block["nbt"]["final_state"])
            if kind == "gravel":
                gravel.append((index, *map(int, block["pos"])))
            assert kind not in ("structure_void", "structure_block")
        if "nbt" not in block:
            continue
        state = palette[block["state"]]
        kind = path(state.get("Name", state.get("id")))
        if kind not in ("jigsaw", "chest", "barrel", "dispenser", "decorated_pot",
                        "vault", "trial_spawner", "spawner"):
            continue
        props = state.get("Properties", state.get("properties"))
        blocks.append((kind, tuple(map(int, block["pos"])), block["nbt"].unpack(),
                       props.unpack() if props else {}))
    if family == "pillager_outpost":
        # One marker per occupied cage even when two allays share its block.
        cages = {}
        for entity in base.get("entities", ()):
            cages[tuple(map(int, entity["blockPos"]))] = path(entity["nbt"]["id"])
        for pos, mob in cages.items():
            blocks.append(("mob", pos, {"id": mob}, {}))
    dig = (len(base["blocks"]), tuple(gravel)) if gravel else None
    return tuple(map(int, base["size"])), blocks, dig


def read_jar(directory, version, cache):
    pools, templates, loot = defaultdict(dict), defaultdict(dict), {}
    with server_jar(directory, version) as jar:
        for name in sorted(jar.namelist()):
            parts = name.split("/")
            if parts[:2] != ["data", "minecraft"] or len(parts) < 5:
                continue
            if parts[2:4] == ["worldgen", "template_pool"] and parts[4] in FAMILIES and name.endswith(".json"):
                pools[parts[4]]["/".join(parts[4:])[:-5]] = json.loads(jar.read(name))
            if (parts[2] in ("structure", "structures") and
                    parts[3] in FAMILIES and name.endswith(".nbt")):
                info = jar.getinfo(name)
                key = (name, info.CRC, info.file_size)
                if key not in cache:
                    cache[key] = template(jar.read(name), parts[3])
                templates[parts[3]]["/".join(parts[3:])[:-4]] = cache[key]
            if (parts[2] in ("loot_tables", "loot_table")
                    and parts[3] in ("chests", "dispensers", "pots", "barrels", "archaeology")
                    and any(f in name for f in FAMILIES) and name.endswith(".json")):
                loot["/".join(parts[3:])[:-5]] = json.loads(jar.read(name))
    return pools, templates, loot


def profession(name):
    if name.startswith("village/") and "/houses/" in name:
        for token, job in JOBS.items():
            if token in name.rsplit("/", 1)[1]:
                return "JIGSAW_" + job
    return "JIGSAW_NONE"


def marker(name, kind, pos, nbt, props):
    table = path(nbt["LootTable"]) if "LootTable" in nbt else None
    detail, fixed = None, ()
    if kind == "mob":
        detail = nbt["id"]
    elif kind == "vault":
        if props["ominous"] == "true":
            kind = "ominous_vault"
        table = path(nbt.get("config", {}).get("loot_table", "chests/trial_chambers/reward"))
    elif kind == "trial_spawner":
        detail = name.rsplit("/", 1)[1]
        if detail == "poison_skeleton":
            detail = "bogged"
    elif kind == "spawner":
        detail = "magma_cube"
    elif not table:
        items = list(nbt.get("Items", ())) or ([nbt["item"]] if "item" in nbt else [])
        fixed = tuple((path(i["id"]), i.get("count", i.get("Count", 1)), i.get("Slot", 0))
                      for i in items)
    return (*pos, "JIGSAW_" + kind.upper(), table, detail, fixed)


def number(index, key):
    return index.setdefault(key, len(index))


def intern(index, rows, data):
    if data not in index:
        index[data] = len(rows)
        rows.extend(data)
    return index[data]


def scalar(x):
    return "NULL" if x is None else str(x)


def string(x):
    return json.dumps(x) if x is not None else None


def array(f, decl, rows, per_line=1):
    print(f"static const {decl} = {{", file=f)
    for i in range(0, len(rows), per_line):
        print("    " + ", ".join(rows[i:i + per_line]) + ",", file=f)
    print("};\n", file=f)


def row(items):
    return "{" + ", ".join(map(scalar, items)) + "}"


class Layout:
    def __init__(self):
        self.pool_keys = {"empty": 0}
        self.joint_names = {"empty": 0}
        self.joints, self.markers, self.choices = [], [], []
        self.joint_ids, self.marker_ids, self.choice_ids = {}, {}, {}
        self.pools = {(0, 0, 0, 0): 0}
        self.pieces = {(None, 0, 0, 0, 0, 0, 0, 0, 0, "JIGSAW_NONE", 0): 0}
        self.digs = {(0, 0, 0, 0, 0, 0): 0}
        self.gravel, self.gravel_ids = [], {}
        self.versions = {}

    def connector(self, pos, nbt, props):
        # 1.14 and 1.15 share a single bidirectional attachment identifier.
        legacy = nbt.get("attachement_type")
        name = path(nbt.get("name", legacy))
        target = path(nbt.get("target", legacy))
        pool = path(nbt.get("pool", nbt.get("target_pool")))
        if "orientation" in props:
            front, top = props["orientation"].split("_")
        else:
            front, top = props["facing"], "up"
        roll = nbt.get("joint", "rollable" if front in ("up", "down") else "aligned")
        return (*pos, DIRECTIONS.index(front), DIRECTIONS.index(top), int(roll == "rollable"),
                nbt.get("selection_priority", 0), nbt.get("placement_priority", 0),
                number(self.pool_keys, pool), number(self.joint_names, name),
                number(self.joint_names, target))

    def piece(self, group, element):
        kind = path(element["element_type"])
        if kind == "empty_pool_element":
            return 0
        markers = []
        dig = 0
        projection = int(element["projection"] == "terrain_matching")
        if kind == "feature_pool_element":
            name = "feature/" + path(element["feature"])
            size = (1, 1, 1)
            projection = 2
            joints = [(0, 0, 0, 4, 2, 1, 0, 0, 0, number(self.joint_names, "bottom"), 0)]
        else:
            # A composite pool element has the first template's joints and
            # places all its layers at the same origin with a shared rotation.
            layers = [path(e["location"]) for e in element.get("elements", [element])]
            name = layers[0]
            # Vanilla keeps this missing template in the weighted pool. It
            # still costs a rotation shuffle but provides no attachment points.
            if name == "ancient_city/walls/intact_horizontal_wall_stairs_5" and name not in group:
                group[name] = ((0, 0, 0), [], None)
            size = tuple(max(group[layer][0][axis] for layer in layers) for axis in range(3))
            joints = [self.connector(pos, nbt, props) for ty, pos, nbt, props in group[name][1]
                      if ty == "jigsaw"]
            for layer in layers:
                for ty, pos, nbt, props in group[layer][1]:
                    if ty not in ("jigsaw", "structure_block"):
                        m = marker(layer, ty, pos, nbt, props)
                        if layer == "pillager_outpost/watchtower_overgrown":
                            # An intact block in this overlay replaces the
                            # original chest in place with a new loot seed.
                            assert markers == [m] and ty == "chest"
                            markers[0] = (*m[:3], "JG_TOWER_CHEST", *m[4:])
                        else:
                            markers.append(m)
            if group[name][2]:
                blocks, gravel = group[name][2]
                decay, common, rare = {
                    "trail_ruins_houses_archaeology": (1, 6, 3),
                    "trail_ruins_roads_archaeology": (1, 2, 0),
                    "trail_ruins_tower_top_archaeology": (0, 2, 0),
                }[path(element["processors"])]
                offset = intern(self.gravel_ids, self.gravel, gravel)
                dig = number(self.digs, (offset, len(gravel), blocks, decay, common, rare))
        assert sum(m[4] is not None and "VAULT" not in m[3] for m in markers) <= 4
        return number(self.pieces, (name,
                      intern(self.joint_ids, self.joints, tuple(joints)),
                      intern(self.marker_ids, self.markers, tuple(markers)),
                      len(joints), len(markers), *size, projection, profession(name), dig))

    def add(self, version, pools, templates, early):
        record = {}
        references = set()
        starts = [key for key in STARTS.values() if key.startswith("village/")]
        for tag, first in (("OUTPOST", "1.14.4"), ("BASTION", "1.16.1"),
                           ("CITY", "1.19.2"), ("TRAIL", "1.20.6"), ("TRIAL", "1.21.1")):
            if VERSIONS.index(version) >= VERSIONS.index(first):
                starts.append(STARTS[tag])
        for family in FAMILIES:
            if family not in templates or (family == "trial_chambers" and version == "1.20.6"):
                continue
            group = templates[family]
            registry = pools.get(family, early.get(family, {}))
            for key, pool in sorted(registry.items()):
                if key == "village/desert/camel" and "village/desert/camel_spawn" not in group:
                    continue
                choices = []
                for entry in pool["elements"]:
                    if (path(entry["element"].get("location")) == "pillager_outpost/feature_cage_with_allays"
                            and "pillager_outpost/feature_cage_with_allays" not in group):
                        continue  # The earliest outposts predate allays.
                    piece = self.piece(group, entry["element"])
                    choices.extend([piece] * entry["weight"])
                first = intern(self.choice_ids, self.choices, tuple(choices))
                fallback = number(self.pool_keys, path(pool["fallback"]))
                pieces = list(self.pieces)
                references.add(fallback)
                for piece in set(choices):
                    _, offset, _, count, *_ = pieces[piece]
                    references.update(j[8] for j in self.joints[offset:offset + count])
                height = max((pieces[i][6] for i in choices), default=0)
                record[number(self.pool_keys, key)] = number(
                    self.pools, (first, len(choices), fallback, height))
        pool_rows = list(self.pools)
        for key in starts:
            pool_id = record.get(self.pool_keys.get(key), 0)
            first, count, _, _ = pool_rows[pool_id]
            if not count or 0 in self.choices[first:first + count]:
                raise ValueError(f"{version} requires a non-empty start pool for {key}")
        aliases = {f"trial_chambers/spawner/contents/{role}" for role in TRIAL_ROLES}
        for key, index in self.pool_keys.items():
            if index and index in references and index not in record and key not in aliases:
                raise ValueError(f"{version} has no pool for {key}")
        if not self.versions or record != list(self.versions.values())[-1]:
            self.versions[version] = record

    def write(self, f):
        assert max(len(self.pools), len(self.joints), len(self.pieces),
                   len(self.markers), len(self.choices), len(self.pool_keys),
                   len(self.joint_names)) < 65536
        assert max(max(p[3:8]) for p in self.pieces) < 256
        assert all(0 <= value < 256 for joint in self.joints for value in joint[:8])
        assert len(self.gravel) < 65536 and len(self.digs) < 256
        assert all(max(g[1:]) < 256 for g in self.gravel)
        assert max(d[2] for d in self.digs) < 65536
        print("// Generated by tools/jigsaw/generate.py. Placement metadata only.\n", file=f)
        for tag, key in STARTS.items():
            print(f"#define JG_{tag} {self.pool_keys[key]}", file=f)
        print(f"#define JG_ANCHOR {self.joint_names['city_anchor']}", file=f)
        print(f"#define JG_JOINTS {max(p[3] for p in self.pieces)}", file=f)
        print(f"#define JG_CHOICES {max(p[1] for p in self.pools)}", file=f)
        print(f"#define JG_PRIORITY {max(j[7] for j in self.joints)}", file=f)
        print(f"#define JG_POOL_KEYS {len(self.pool_keys)}\n", file=f)
        print(f"#define JG_DIG_BLOCKS {max(d[2] for d in self.digs)}\n", file=f)
        array(f, "JgGravel jg_gravel[]", [row(g) for g in self.gravel], 5)
        array(f, "JgDig jg_digs[]", [row(d) for d in self.digs])
        for role, mobs in TRIAL_ROLES.items():
            prefix = "trial_chambers/spawner/"
            key = self.pool_keys[prefix + "contents/" + role]
            print(f"#define JG_ALIAS_{role.upper()} {key}", file=f)
            array(f, f"uint16_t jg_{role}[]",
                  [str(self.pool_keys[prefix + role + "/" + mob]) for mob in mobs], 8)
        array(f, "JgJoint jg_joints[]", [row(j) for j in self.joints])
        stacks, ids, markers = [], {}, []
        for m in self.markers:
            pos = intern(ids, stacks, m[6])
            markers.append(row((*m[:4], string(m[4]), string(m[5]), pos, len(m[6]))))
        assert len(stacks) < 65536
        array(f, "JigsawItem jg_items[]", [row((string(i), n, slot)) for i, n, slot in stacks])
        array(f, "JgMarker jg_markers[]", markers)
        array(f, "JgTemplate jg_templates[]", [
            row((string(p[0]), *p[1:])) for p in self.pieces])
        array(f, "uint16_t jg_choices[]", list(map(str, self.choices)), 16)
        array(f, "JgPool jg_pools[]", [row(p) for p in self.pools])
        print("static const struct { int mc; uint16_t pools[JG_POOL_KEYS]; } jg_versions[] = {", file=f)
        for version, record in reversed(self.versions.items()):
            print("    {" + mc(version) + ", {", file=f)
            ids = [str(record.get(i, 0)) for i in range(len(self.pool_keys))]
            for i in range(0, len(ids), 16):
                print("        " + ", ".join(ids[i:i + 16]) + ",", file=f)
            print("    }},", file=f)
        print("};", file=f)


def generate(read, directory):
    layout = Layout()
    tables = Loot()
    early, _, _ = read("1.19.4")  # first non-experimental data-driven pools
    for version in VERSIONS:
        print("Reading", version, flush=True)
        pools, templates, loot = read(version)
        layout.add(version, pools, templates, early)
        tables.add(version, loot)
    mansion_data = io.StringIO()
    mansion.generate(directory, VERSIONS, tables, server_jar, mansion_data)
    (ROOT / "features/mansion_data.inc").write_text(mansion_data.getvalue(), newline="\n")
    tables.write(ROOT / "loot")
    with (ROOT / "features/jigsaw_data.inc").open("w", newline="\n") as f:
        layout.write(f)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="directory of <version>.jar files")
    args = parser.parse_args()
    cache = {}
    generate(lambda version: read_jar(args.directory, version, cache), args.directory)
