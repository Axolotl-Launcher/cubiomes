#include "jigsaw.h"
#include "layout_internal.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

// Data indices are private so a new template or pool does not change the ABI.
typedef struct {
    uint8_t x, y, z, front, top, rollable, selection, placement;
    uint16_t pool, name, target;
} JgJoint;

typedef struct {
    uint8_t x, y, z, type;
    const char *table, *mob;
    uint16_t items, count;
} JgMarker;

typedef struct {
    const char *name;
    uint16_t joints, markers;
    uint8_t jointCount, markerCount, sx, sy, sz, projection, job, dig;
} JgTemplate;

typedef struct {
    uint16_t first, count, fallback, height;
} JgPool;

typedef struct {
    uint16_t index;
    uint8_t x, y, z;
} JgGravel;

typedef struct {
    uint16_t first, count, blocks;
    uint8_t decay, common, rare;
} JgDig;

enum { JG_TOWER_CHEST = 255 };

#include "jigsaw_data.inc"

enum { RIGID, TERRAIN, FEATURE };
enum { NORTH, EAST, SOUTH, WEST, DOWN, UP };
static const Pos3 step[6] = {
    {0,0,-1}, {1,0,0}, {0,0,1}, {-1,0,0}, {0,-1,0}, {0,1,0}
};

typedef struct {
    const JgTemplate *tpl;
    int space, next;
    int children, sibling;
} Node;

typedef struct {
    int mc, depth, count, capacity, expand, project, error;
    int head[JG_PRIORITY + 1], tail[JG_PRIORITY + 1];
    uint16_t pools[JG_POOL_KEYS];
    uint64_t rnd;
    int roots;
    Piece bounds;
    Piece *pieces;
    Node *nodes;
    JgSurface *surface;
    JigsawOptions *options;
} Layout;

static int direction(int dir, int rot)
{
    return dir < DOWN ? (dir + rot) & 3 : dir;
}

static Pos3 subtract(Pos3 a, Pos3 b)
{
    return (Pos3){a.x - b.x, a.y - b.y, a.z - b.z};
}

static void initPiece(Piece *p, const JgTemplate *tpl, Pos3 origin, int rot, int depth)
{
    Pos3 end = add(origin, rotate(tpl->sx - 1, tpl->sy - 1, tpl->sz - 1, rot));
    *p = (Piece){
        .name = tpl->name, .pos = origin, .rot = rot, .depth = depth, .type = tpl->job,
        .bb0 = {minInt(origin.x, end.x), origin.y, minInt(origin.z, end.z)},
        .bb1 = {maxInt(origin.x, end.x), end.y, maxInt(origin.z, end.z)}
    };
}

static int inside(const Piece *p, Pos3 pos)
{
    return pos.x >= p->bb0.x && pos.x <= p->bb1.x &&
           pos.y >= p->bb0.y && pos.y <= p->bb1.y &&
           pos.z >= p->bb0.z && pos.z <= p->bb1.z;
}

// A connector facing into its own piece opens a separate collision space.
// Siblings in that space collide with each other, but not with their parent.
static int fits(const Layout *g, const Piece *p, int space)
{
    const Piece *limit = space ? &g->pieces[space - 1] : &g->bounds;
    if (!inside(limit, p->bb0) || !inside(limit, p->bb1))
        return 0;
    int first = space ? g->nodes[space - 1].children : g->roots;
    for (int i = first; i >= 0; i = g->nodes[i].sibling) {
        const Piece *b = &g->pieces[i];
        if (p->bb0.x <= b->bb1.x && p->bb1.x >= b->bb0.x &&
            p->bb0.z <= b->bb1.z && p->bb1.z >= b->bb0.z &&
            p->bb0.y <= b->bb1.y && p->bb1.y >= b->bb0.y)
            return 0;
    }
    return 1;
}

static int surfaceY(Layout *g, int x, int z)
{
    if (g->options && g->options->height) {
        int y = g->options->height(g->options->data, x, z);
        if (y >= (g->mc < MC_1_18 ? 0 : -64) && y <= (g->mc < MC_1_18 ? 256 : 320))
            return y;
        g->error = 1;
        return 0;
    }
    return jigsawSurfaceY(g->surface, x, z);
}

static void shuffle(uint64_t *rnd, uint16_t *a, int count)
{
    for (int i = count; i > 1; i--) {
        int j = nextInt(rnd, i);
        uint16_t tmp = a[i - 1];
        a[i - 1] = a[j];
        a[j] = tmp;
    }
}

static void skipShuffle(uint64_t *rnd, int count)
{
    // A bounded Java draw may reject and advance more than once.
    for (int i = count; i > 1; i--)
        nextInt(rnd, i);
}

static void joints(Layout *g, const JgTemplate *tpl, uint16_t *order)
{
    for (int i = 0; i < tpl->jointCount; i++)
        order[i] = tpl->joints + i;
    shuffle(&g->rnd, order, tpl->jointCount);
    // Stable priority sort preserves the shuffled order of ties.
    for (int i = 1; i < tpl->jointCount; i++) {
        uint16_t item = order[i];
        int j = i;
        while (j > 0 && jg_joints[order[j - 1]].selection < jg_joints[item].selection) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = item;
    }
}

static const JgPool *pool(const Layout *g, int key)
{
    return &jg_pools[g->pools[key]];
}

// Trial chambers choose one alias per role for the entire structure. The two
// ranged roles share a roll. This stream is independent of the layout RNG.
static void trialAliases(Layout *g, uint64_t seed, Pos3 pos)
{
    uint64_t rnd;
    setSeed(&rnd, seed);
    rnd = jAtPos(nextLong(&rnd), pos.x, pos.y, pos.z);
    int ranged = nextInt(&rnd, 3);
    g->pools[JG_ALIAS_RANGED] = g->pools[jg_ranged[ranged]];
    g->pools[JG_ALIAS_SLOW_RANGED] = g->pools[jg_slow_ranged[ranged]];
    g->pools[JG_ALIAS_MELEE] = g->pools[jg_melee[nextInt(&rnd, 3)]];
    g->pools[JG_ALIAS_SMALL_MELEE] = g->pools[jg_small_melee[nextInt(&rnd, 4)]];
}

static void enqueue(Layout *g, const JgTemplate *tpl, int space, int priority)
{
    int i = g->count++;
    // The collision list is local to a space and independent of the queue.
    int *first = space ? &g->nodes[space - 1].children : &g->roots;
    g->nodes[i] = (Node){tpl, space, -1, -1, *first};
    *first = i;
    if (g->options && tpl->job)
        g->options->professions[tpl->job]++;
    if (g->pieces[i].depth > g->depth)
        return;
    if (g->head[priority] < 0)
        g->head[priority] = i;
    else
        g->nodes[g->tail[priority]].next = i;
    g->tail[priority] = i;
}

static int dequeue(Layout *g)
{
    for (int p = JG_PRIORITY; p >= 0; p--) {
        int i = g->head[p];
        if (i >= 0) {
            g->head[p] = g->nodes[i].next;
            return i;
        }
    }
    return -1;
}

// Villages and outposts reserve space for children of short templates.
static int expansion(const Layout *g, const JgTemplate *tpl)
{
    if (tpl->sy > 16)
        return 0;
    int height = 0;
    for (int i = 0; i < tpl->jointCount; i++) {
        const JgJoint *j = &jg_joints[tpl->joints + i];
        Pos3 p = add((Pos3){j->x, j->y, j->z}, step[j->front]);
        if ((unsigned)p.x >= tpl->sx || (unsigned)p.y >= tpl->sy || (unsigned)p.z >= tpl->sz)
            continue;
        const JgPool *a = pool(g, j->pool);
        const JgPool *b = pool(g, a->fallback);
        height = maxInt(height, maxInt(a->height, b->height));
    }
    return height;
}

static int extend(Layout *g, int parent, const JgJoint *joint)
{
    const Piece *p = &g->pieces[parent];
    const Node *node = &g->nodes[parent];
    const JgPool *main = pool(g, joint->pool);
    const JgPool *fallback = pool(g, main->fallback);
    int count = p->depth == g->depth ? 0 : main->count;
    if (!count && !fallback->count)
        return 1;

    uint16_t choices[2 * JG_CHOICES];
    memcpy(choices, jg_choices + main->first, count * sizeof(*choices));
    shuffle(&g->rnd, choices, count);
    // Through 1.18 fastutil shuffles weighted pools all the way through
    // nextInt(1). The connector and rotation shuffles use Collections.
    if (g->mc <= MC_1_18 && count)
        nextInt(&g->rnd, 1);
    memcpy(choices + count, jg_choices + fallback->first, fallback->count * sizeof(*choices));
    shuffle(&g->rnd, choices + count, fallback->count);
    if (g->mc <= MC_1_18 && fallback->count)
        nextInt(&g->rnd, 1);
    count += fallback->count;

    int front = direction(joint->front, p->rot);
    int opposite = front < DOWN ? (front + 2) & 3 : front ^ 1;
    int top = direction(joint->top, p->rot);
    Pos3 at = add(p->pos, rotate(joint->x, joint->y, joint->z, p->rot));
    Pos3 to = add(at, step[front]);
    int space = inside(p, to) ? parent + 1 : node->space;
    int height = INT_MIN;
    // A weighted pool can contain hundreds of copies of one template. Once
    // every rotation and joint failed, only the shuffles matter on a retry.
    uint64_t tried[(sizeof(jg_templates) / sizeof(*jg_templates) + 63) / 64] = {0};
    for (int i = 0; i < count && choices[i]; i++) {
        int id = choices[i];
        const JgTemplate *tpl = &jg_templates[id];
        uint64_t bit = 1ULL << (id & 63);
        if (tried[id >> 6] & bit) {
            skipShuffle(&g->rnd, 4);
            for (int r = 0; r < 4; r++)
                skipShuffle(&g->rnd, tpl->jointCount);
            continue;
        }
        tried[id >> 6] |= bit;
        uint16_t rotations[] = {0, 1, 2, 3};
        shuffle(&g->rnd, rotations, 4);
        for (int r = 0; r < 4; r++) {
            int rot = rotations[r];
            uint16_t order[JG_JOINTS];
            // Even failed orientations consume a complete joint shuffle.
            joints(g, tpl, order);
            for (int j = 0; j < tpl->jointCount; j++) {
                const JgJoint *child = &jg_joints[order[j]];
                if (child->name != joint->target || direction(child->front, rot) != opposite)
                    continue;
                if (!joint->rollable && direction(child->top, rot) != top)
                    continue;
                Pos3 origin = subtract(to, rotate(child->x, child->y, child->z, rot));
                if (node->tpl->projection == TERRAIN || tpl->projection == TERRAIN) {
                    if (height == INT_MIN)
                        height = surfaceY(g, at.x, at.z);
                    if (g->error)
                        return 0;
                    origin.y = height - child->y;
                }
                Piece result;
                initPiece(&result, tpl, origin, rot, p->depth + 1);
                if (g->expand) {
                    int extra = expansion(g, tpl);
                    if (extra)
                        result.bb1.y = maxInt(result.bb1.y, result.bb0.y + extra + 1);
                }
                if (!fits(g, &result, space))
                    continue;
                if (g->count >= g->capacity)
                    return 0;
                g->pieces[g->count] = result;
                enqueue(g, tpl, space, joint->placement);
                return 1;
            }
        }
    }
    return 1;
}

static int startPool(int stype, const StructureVariant *sv, int mc)
{
    switch (stype) {
    case Village:
        if (mc < MC_1_14 || !sv || !isViableFeatureBiome(mc, Village, sv->biome))
            return 0;
        switch (sv->biome) {
        case plains: case meadow: return JG_PLAINS;
        case desert: return JG_DESERT;
        case savanna: return JG_SAVANNA;
        case snowy_tundra: return JG_SNOWY;
        case taiga: return JG_TAIGA;
        default: return 0;
        }
    case Bastion: return mc >= MC_1_16_1 ? JG_BASTION : 0;
    case Ancient_City: return mc >= MC_1_19_2 ? JG_CITY : 0;
    case Trial_Chambers: return mc >= MC_1_21_1 ? JG_TRIAL : 0;
    case Outpost: return mc >= MC_1_14 ? JG_OUTPOST : 0;
    case Trail_Ruins: return mc >= MC_1_20 ? JG_TRAIL : 0;
    default: return 0;
    }
}

static const uint16_t *versionPools(int mc)
{
    for (size_t i = 0; i < sizeof(jg_versions) / sizeof(*jg_versions); i++)
        if (mc >= jg_versions[i].mc) return jg_versions[i].pools;
    return NULL;
}

int layoutStartRoot(int mc, int type, int biome, int index, LayoutRoot *out)
{
    StructureVariant variant = {.biome = biome};
    int key = startPool(type, &variant, mc);
    const uint16_t *pools = versionPools(mc);
    if (!key || !pools) return 0;
    const JgPool *p = jg_pools + pools[key];
    if ((unsigned)index >= p->count) return 0;
    const JgTemplate *t = jg_templates + jg_choices[p->first + index];
    *out = (LayoutRoot){t->name, t->sx, t->sz, {0}};
    if (type == Ancient_City) {
        for (int i = 0; i < t->jointCount; i++) {
            const JgJoint *j = jg_joints + t->joints + i;
            if (j->name == JG_ANCHOR) {
                out->anchor = (Pos3){j->x, j->y, j->z};
                break;
            }
        }
    }
    return p->count;
}

static int startHeight(Layout *g, uint64_t seed, int x, int z)
{
    if (!g->options || !g->options->height)
        g->surface = layoutSurface(g->mc, g->options ? g->options->flags : 0, seed);
    return surfaceY(g, x, z);
}

static int validStart(int x, int z)
{
    return x >= -30000000 && x <= 30000000 && z >= -30000000 && z <= 30000000;
}

static const JgTemplate *start(Layout *g, int stype, const StructureVariant *sv,
        uint64_t seed, int x, int z, Pos3 *center)
{
    int root = startPool(stype, sv, g->mc);
    const uint16_t *pools = versionPools(g->mc);
    if (!root || !pools) return NULL;
    memcpy(g->pools, pools, sizeof(g->pools));
    g->project = stype == Village || stype == Outpost || stype == Trail_Ruins;
    g->rnd = chunkGenerateRnd(seed, x >> 4, z >> 4);
    x &= ~15;
    z &= ~15;
    int y = 0;
    g->depth = 6;
    if (stype == Outpost || stype == Trail_Ruins) {
        g->depth = 7;
        y = stype == Trail_Ruins ? -15 : 0;
    } else if (stype == Ancient_City) {
        y = -27;
        g->depth = 7;
    } else if (stype == Trial_Chambers) {
        y = nextInt(&g->rnd, 21) - 40;
        g->depth = 20;
        trialAliases(g, seed, (Pos3){x, y, z});
    } else if (stype == Bastion) {
        y = 33;
    }
    const JgPool *first = pool(g, root);
    int rot, index;
    if (g->mc == MC_1_16_1 && stype == Bastion) {
        index = nextInt(&g->rnd, first->count);
        rot = nextInt(&g->rnd, 4);
        nextInt(&g->rnd, 1); // each 1.16.1 bastion type has its own singleton pool
    } else {
        rot = nextInt(&g->rnd, 4);
        index = nextInt(&g->rnd, first->count);
    }
    const JgTemplate *tpl = &jg_templates[jg_choices[first->first + index]];
    Pos3 origin = {x, y - 1, z};
    if (stype == Ancient_City) {
        uint16_t order[JG_JOINTS];
        joints(g, tpl, order);
        for (int i = 0; i < tpl->jointCount; i++) {
            const JgJoint *j = &jg_joints[order[i]];
            if (j->name == JG_ANCHOR) {
                origin = subtract(origin, rotate(j->x, j->y, j->z, rot));
                break;
            }
        }
    }
    Piece *p = g->pieces;
    initPiece(p, tpl, origin, rot, 0);
    int cx = (p->bb0.x + p->bb1.x) / 2;
    int cz = (p->bb0.z + p->bb1.z) / 2;
    if (g->project) {
        int height = startHeight(g, seed, cx, cz);
        if (g->error)
            return NULL;
        y += height;
        p->pos.y += height;
        p->bb0.y += height;
        p->bb1.y += height;
    }
    *center = (Pos3){cx, y, cz};
    return tpl;
}

int getJigsawStart(Pos3 *center, int stype, const StructureVariant *sv,
        int mc, uint64_t seed, int x, int z, JigsawOptions *options)
{
    if (!center || !validStart(x, z))
        return 0;
    Piece piece;
    Layout g = {.mc = mc, .pieces = &piece, .options = options};
    if (stype == Abandoned_Camp) {
        if (mc < MC_26_3) return 0;
        uint64_t rng = chunkGenerateRnd(seed, x >> 4, z >> 4);
        *center = campCenter(x & ~15, z & ~15, &rng);
        center->y = startHeight(&g, seed, center->x, center->z);
        return !g.error;
    }
    return start(&g, stype, sv, seed, x, z, center) != NULL;
}

static void beginExpansion(Layout *g, int stype, const JgTemplate *tpl, Pos3 center)
{
    int cx = center.x, y = center.y, cz = center.z;
    int radius = stype == Ancient_City || stype == Trial_Chambers ? 116 : 80;
    int low = stype == Bastion || g->mc < MC_1_18 ? 0 : -64;
    int high = low == 0 ? 255 : 319;
    int padding = stype == Trial_Chambers ? 10 : 0;
    g->bounds.bb0 = (Pos3){cx - radius, maxInt(y - radius, low + padding), cz - radius};
    g->bounds.bb1 = (Pos3){cx + radius, minInt(y + radius, high - padding), cz + radius};
    enqueue(g, tpl, 0, 0);
}

uint64_t getTrailRuinsLootSeed(Pos3 pos)
{
    uint64_t rnd = jAtPos(0, pos.x, pos.y, pos.z);
    return nextLong(&rnd);
}

int isOutpostOvergrown(Pos3 pos)
{
    uint64_t block = jAtPos(0, pos.x, pos.y, pos.z);
    return nextFloat(&block) <= 0.05f;
}

// Both capped processors shuffle the entire template with the same
// positional stream. The rare pass skips the common pass's replacements.
static void excavation(JigsawOptions *out, const Piece *p, int pieceIndex,
        const JgDig *dig, uint64_t seed)
{
    uint16_t order[JG_DIG_BLOCKS], gravel[JG_DIG_BLOCKS] = {0};
    for (int i = 0; i < dig->blocks; i++)
        order[i] = i;
    for (int i = 0; i < dig->count; i++)
        gravel[jg_gravel[dig->first + i].index] = i + 1;
    uint64_t rnd;
    setSeed(&rnd, seed);
    rnd = jAtPos(nextLong(&rnd), p->pos.x, p->pos.y, p->pos.z);
    shuffle(&rnd, order, dig->blocks);
    int found = 0;
    for (int i = 0; i < dig->blocks && found < dig->common + dig->rare; i++) {
        int index = gravel[order[i]];
        if (!index)
            continue;
        const JgGravel *a = &jg_gravel[dig->first + index - 1];
        Pos3 pos = add(p->pos, rotate(a->x, a->y, a->z, p->rot));
        if (dig->decay) {
            // Gravel converted to dirt or coarse dirt cannot be brushed.
            uint64_t block = jAtPos(0, pos.x, pos.y, pos.z);
            if (nextFloat(&block) < 0.2f || nextFloat(&block) < 0.1f)
                continue;
        }
        recordMarker(out, (JigsawMarker){
            .pos = pos, .pieceIndex = pieceIndex, .type = JIGSAW_SUSPICIOUS_GRAVEL,
            .chestIndex = -1, .lootTable = found < dig->common
                ? "archaeology/trail_ruins_common" : "archaeology/trail_ruins_rare"
        });
        found++;
    }
}

static void markers(Layout *g, uint64_t seed, StructureSaltConfig salt)
{
    JigsawOptions *out = g->options;
    Decoration streams[16][16] = {0};
    for (int i = 0; i < g->count; i++) {
        Piece *p = &g->pieces[i];
        const JgTemplate *tpl = g->nodes[i].tpl;
        if (out && tpl->dig)
            excavation(out, p, i, &jg_digs[tpl->dig], seed);
        if (tpl->projection == FEATURE) {
            Decoration *stream = streamAt(streams, p->pos, g->mc, seed, salt);
            if (!out || !out->advanceFeature ||
                    !out->advanceFeature(out->data, p, &stream->random))
                stream->estimated = 1;
        }
        for (int m = 0; m < tpl->markerCount; m++) {
            const JgMarker *a = &jg_markers[tpl->markers + m];
            Pos3 pos = add(p->pos, rotate(a->x, a->y, a->z, p->rot));
            int chest = -1;
            int type = a->type == JG_TOWER_CHEST ? JIGSAW_CHEST : a->type;
            if (type <= JIGSAW_DECORATED_POT) {
                Decoration *stream = streamAt(streams, pos, g->mc, seed, salt);
                uint64_t loot = absNextLong(&stream->random);
                // The overgrown layer can overwrite the same chest.
                if (a->type == JG_TOWER_CHEST && isOutpostOvergrown(pos))
                    loot = absNextLong(&stream->random);
                if (a->table) {
                    if ((size_t)p->chestCount >= sizeof(p->chestPoses) / sizeof(*p->chestPoses)) {
                        g->error = 1;
                        return;
                    }
                    chest = p->chestCount++;
                    p->chestPoses[chest] = (Pos){pos.x, pos.z};
                    p->lootSeeds[chest] = loot;
                    p->additionalData |= stream->estimated << chest;
                    p->lootTables[chest] = a->table;
                }
            }
            if (out)
                recordMarker(out, (JigsawMarker){
                    pos, i, type, chest, a->table, a->mob,
                    a->count ? jg_items + a->items : NULL, a->count
                });
        }
    }
}

int getJigsawPieces(Piece *list, int n, int stype, StructureSaltConfig ssconf,
        const StructureVariant *sv, int mc, uint64_t seed, int posX, int posZ,
        JigsawOptions *options)
{
    resetLayoutOptions(options);
    if (!list || n <= 0 || (size_t)n > SIZE_MAX / sizeof(Node) || !validStart(posX, posZ))
        return -1;
    Layout g = {
        .mc = mc, .capacity = n, .pieces = list,
        .expand = stype == Village || stype == Outpost,
        .options = options, .roots = -1
    };
    Pos3 center;
    const JgTemplate *tpl = start(&g, stype, sv, seed, posX, posZ, &center);
    if (!tpl)
        return -1;
    for (int i = 0; i <= JG_PRIORITY; i++)
        g.head[i] = -1;
    g.nodes = malloc((size_t)n * sizeof(Node));
    if (!g.nodes)
        return -1;
    beginExpansion(&g, stype, tpl, center);
    for (int i; (i = dequeue(&g)) >= 0;) {
        const JgTemplate *tpl = g.nodes[i].tpl;
        uint16_t order[JG_JOINTS];
        joints(&g, tpl, order);
        for (int j = 0; j < tpl->jointCount; j++) {
            if (!extend(&g, i, &jg_joints[order[j]])) {
                if (options && !g.error)
                    options->truncated = 1;
                goto done;
            }
        }
    }
done:
    if (!g.error)
        markers(&g, seed, ssconf);
    free(g.nodes);
    return g.error ? -1 : g.count;
}
