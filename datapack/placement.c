#include "structures.h"
#include <limits.h>
#include <math.h>
#define PI 3.14159265358979323846

static int allocateRings(Builder *b, Placement *p)
{
    Structures *s = b->pack->structures;
    if ((s->rings += p->count) > 4096)
        return dpFail(b, "Too many concentric ring positions", NULL);
    p->rings = dpAlloc(b, p->count, sizeof(Pos));
    return p->rings != NULL;
}

int dpVanillaRings(Builder *b, Placement *p)
{
    p->count = 128;
    p->distance = 32;
    p->spread = 3;
    p->frequency = 1;
    p->vanilla = Stronghold;
    return dpResolveTag(b, "stronghold_biased_to", &p->preferred, NULL) && allocateRings(b, p);
}

static Placement *otherSet(Builder *b, const char *name, int depth)
{
    Resource *r = dpGet(b, DP_REG_STRUCTURE_SET, name);
    if (r && r->compiled) return r->compiled;
    Placement *p = dpAlloc(b, 1, sizeof(*p));
    if (!p) return NULL;
    if (r) {
        if (r->busy) {
            dpFail(b, "Circular exclusion zone", name);
            return NULL;
        }
        r->busy = 1;
        if (!dpPlacement(b, p, field(r->json, "placement"), depth+1)) return NULL;
        r->busy = 0;
        r->compiled = p;
        return p;
    }
    if (vanilla(name, "strongholds")) return b->pack->structures->strongholds;
    for (int type = 1; type < FEATURE_NUM; type++) {
        StructureConfig config;
        if (!vanilla(name, dpSetName(type)) || !getStructureConfig(type, b->pack->mc, &config))
            continue;
        p->vanilla = type;
        p->spacing = config.regionSize;
        p->frequency = 1;
        if (p->spacing > 0) return p;
    }
    dpFail(b, "Unknown excluded structure set", name);
    return NULL;
}

int dpPlacement(Builder *b, Placement *p, const cJSON *v, int depth)
{
    if (depth > 8) return dpFail(b, "Exclusion zones nested too deeply", NULL);
    if (typeIs(v, "random_spread")) {
        if (!dpInt(field(v, "spacing"), 1, 4096, &p->spacing) ||
            !dpInt(field(v, "separation"), 0, p->spacing-1, &p->separation))
            return dpFail(b, "Expected spacing greater than separation", NULL);
        const char *spread = string(field(v, "spread_type"));
        p->triangular = vanilla(spread, "triangular");
        if (spread && !p->triangular && !vanilla(spread, "linear"))
            return dpFail(b, "Unknown random spread type", spread);
    } else if (typeIs(v, "concentric_rings")) {
        if (!dpInt(field(v, "distance"), 0, 1023, &p->distance) ||
            !dpInt(field(v, "spread"), 1, 1023, &p->spread) ||
            !dpInt(field(v, "count"), 1, 4095, &p->count))
            return dpFail(b, "Invalid concentric ring placement", NULL);
        if (!dpTag(b, field(v, "preferred_biomes"), &p->preferred) || !allocateRings(b, p))
            return 0;
    } else {
        if (!string(field(v, "type"))) return dpFail(b, "Missing placement type", NULL);
        b->pack->warnings |= DP_PLACEMENT;
        return 1;
    }
    // JsonOps narrows an integral JSON number to a signed Java int before
    // the placement codec checks that it is nonnegative.
    double salt;
    if (!dpNumber(field(v, "salt"), 9007199254740991.0, &salt) || salt < 0 ||
        salt != floor(salt) || (uint32_t)(uint64_t)salt > INT_MAX)
        return dpFail(b, "Invalid structure salt", NULL);
    p->salt = (int)(uint32_t)(uint64_t)salt;
    const char *method = string(field(v, "frequency_reduction_method"));
    if (vanilla(method, "legacy_type_1")) p->reduction = 1;
    else if (vanilla(method, "legacy_type_2")) p->reduction = 2;
    else if (vanilla(method, "legacy_type_3")) p->reduction = 3;
    else if (method && !vanilla(method, "default"))
        return dpFail(b, "Unknown frequency reduction method", method);
    double frequency = 1;
    if (field(v, "frequency") && (!dpNumber(field(v, "frequency"), 1, &frequency) || frequency < 0))
        return dpFail(b, "Invalid placement frequency", NULL);
    p->frequency = (float)frequency;
    const cJSON *zone = field(v, "exclusion_zone");
    if (zone) {
        if (!dpInt(field(zone, "chunk_count"), 1, 16, &p->radius))
            return dpFail(b, "Invalid exclusion radius", NULL);
        p->exclude = otherSet(b, string(field(zone, "other_set")), depth);
        if (!p->exclude) return 0;
        p->depth = 1 + p->exclude->depth;
        if (p->depth > 8) return dpFail(b, "Exclusion zones nested too deeply", NULL);
    }
    return 1;
}

// StructurePlacement checks the *potential* placement of excluded sets,
// before structure selection or biome checks. Coordinates here are chunks.
static uint64_t regionSeed(uint64_t seed, int x, int z, int salt)
{
    uint64_t rng;
    setSeed(&rng, seed + 341873128712ULL*x + 132897987541ULL*z + salt);
    return rng;
}

static int frequency(const Placement *p, uint64_t seed, int x, int z)
{
    if (p->frequency >= 1) return 1;
    if (p->frequency <= 0) return 0;
    uint64_t rng;
    switch (p->reduction) {
    case 1: {
        int32_t k = (int32_t)((uint32_t)(x >> 4) ^ ((uint32_t)(z >> 4) << 4));
        setSeed(&rng, seed ^ (uint64_t)(int64_t)k);
        next(&rng, 32);
        float n = 1.0f / p->frequency;
        return nextInt(&rng, (double)n > INT_MAX ? INT_MAX : (int)n) == 0;
    }
    case 2:
        rng = regionSeed(seed, x, z, 10387320);
        return nextFloat(&rng) < p->frequency;
    case 3:
        rng = chunkGenerateRnd(seed, x, z);
        return nextDouble(&rng) < p->frequency;
    default:
        rng = regionSeed(seed, x, z, p->salt);
        return nextFloat(&rng) < p->frequency;
    }
}

static int offset(uint64_t *rng, int n, int triangular)
{
    int a = nextInt(rng, n);
    return triangular ? (a + nextInt(rng, n)) / 2 : a;
}

int dpCandidate(DataPack *dp, Placement *p, int rx, int rz, Pos *at)
{
    if (--dp->structures->budget < 0) return 0;
    uint64_t seed = dp->generator.seed;
    int x, z;
    if (p->count) {
        if (!dpRings(dp, p)) return 0;
        x = p->rings[rx].x;
        z = p->rings[rx].z;
    } else if (p->vanilla) {
        if (!getStructurePos(p->vanilla, dp->mc, seed, rx, rz, at)) return 0;
        x = at->x >> 4;
        z = at->z >> 4;
    } else {
        uint64_t rng = regionSeed(seed, rx, rz, p->salt);
        int n = p->spacing - p->separation;
        x = rx*p->spacing + offset(&rng, n, p->triangular);
        z = rz*p->spacing + offset(&rng, n, p->triangular);
    }
    if (!frequency(p, seed, x, z) ||
        (p->exclude && dpNearby(dp, p->exclude, x, z, p->radius))) return 0;
    *at = (Pos){x * 16, z * 16};
    return 1;
}

int dpNearby(DataPack *dp, Placement *p, int cx, int cz, int radius)
{
    if (!p->frequency) return 0;
    int x0 = p->count ? 0 : floordiv(cx-radius, p->spacing);
    int x1 = p->count ? p->count-1 : floordiv(cx+radius, p->spacing);
    int z0 = p->count ? 0 : floordiv(cz-radius, p->spacing);
    int z1 = p->count ? 0 : floordiv(cz+radius, p->spacing);
    for (int z = z0; z <= z1; z++) {
        for (int x = x0; x <= x1; x++) {
            Pos at;
            if (dp->structures->budget < 0) return 0;
            if (!dpCandidate(dp, p, x, z, &at)) continue;
            int dx = (at.x >> 4) - cx, dz = (at.z >> 4) - cz;
            if (dx >= -radius && dx <= radius && dz >= -radius && dz <= radius)
                return 1;
        }
    }
    return 0;
}

// Prefer a matching biome within 112 blocks using reservoir sampling in
// quart order. 1.19.3 split this RNG from the one advancing the rings.
static Pos adjust(const DataPack *dp, const BiomeSet *preferred, uint64_t *rng, int x, int z)
{
    Pos chunk = {x, z};
    const BiomeSet *possible = &dp->source[dp->generator.dim+1].possible;
    uint64_t matches = 0;
    for (int i = 0; i < 4; i++) matches |= preferred->bits[i] & possible->bits[i];
    if (!matches) return chunk;
    int found = 0;
    uint64_t last = 0;
    int vanilla = dp->generator.dim == DIM_OVERWORLD && !hasDataPackBiomeSource(dp, DIM_OVERWORLD);
    for (int j = z*4+2-28; j <= z*4+2+28; j++) {
        for (int i = x*4+2-28; i <= x*4+2+28; i++) {
            int id = vanilla ? sampleBiomeNoise(&dp->generator.bn, NULL, i, 0, j, &last, 0) :
                getDataPackBiomeAt(dp, 4, i, 0, j);
            if (!hasBiome(preferred, id)) continue;
            if (found == 0 || nextInt(rng, found+1) == 0)
                chunk = (Pos){i >> 2, j >> 2};
            found++;
        }
    }
    return chunk;
}

int dpRings(DataPack *dp, Placement *p)
{
    uint64_t seed = dp->generator.seed;
    int dim = dp->generator.dim;
    if (p->initialized && p->dim == dim && p->seed == seed) return 1;
    uint64_t rng;
    setSeed(&rng, seed);
    double angle = 2.0 * PI * nextDouble(&rng);
    int ring = 0, inRing = 0, spread = p->spread;
    for (int i = 0; i < p->count; i++) {
        double radius = (4.0 + 6.0*ring + (nextDouble(&rng) - 0.5)*2.5) * p->distance;
        int x = (int)floor(cos(angle) * radius + 0.5);
        int z = (int)floor(sin(angle) * radius + 0.5);
        uint64_t local, *r = &rng;
        if (dp->mc > MC_1_19_2) {
            setSeed(&local, nextLong(&rng));
            r = &local;
        }
        p->rings[i] = adjust(dp, &p->preferred, r, x, z);
        angle += 2.0 * PI / spread;
        if (++inRing == spread) {
            ring++;
            inRing = 0;
            spread += 2*spread / (ring+1);
            if (spread > p->count-i) spread = p->count-i;
            angle += nextDouble(&rng) * PI * 2.0;
        }
    }
    p->seed = seed;
    p->dim = dim;
    p->initialized = 1;
    return 1;
}

int getDataPackStronghold(DataPack *dp, int index, int *x, int *z)
{
    if (!dp || !dp->ready || dp->generator.dim != DIM_OVERWORLD || !x || !z ||
        (unsigned)index >= 128 || dp->structures->replaced[Stronghold]) return 0;
    Placement *p = dp->structures->strongholds;
    if (!dpRings(dp, p)) return 0;
    int x0 = p->rings[index].x * 16;
    int z0 = p->rings[index].z * 16;
    if ((dp->structures->modified[Stronghold] || hasDataPackBiomeSource(dp, DIM_OVERWORLD)) &&
        !isViableDataPackStructurePos(dp, Stronghold, x0, z0)) return 0;
    *x = x0 + 4;
    *z = z0 + 4;
    return 1;
}
