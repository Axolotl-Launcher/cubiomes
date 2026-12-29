#include "climate.h"
#include <math.h>
#include <stdio.h>

// The positional random factory uses the MD5 bytes of the resource ID as
// two big-endian salts. This is the runtime equivalent of the constants in
// init_climate_seed, for names only known after loading the pack.
static Xoroshiro nameSalt(const char *name)
{
    static const unsigned rotations[4][4] = {
        {7,12,17,22}, {5,9,14,20}, {4,11,16,23}, {6,10,15,21}
    };
    static const uint32_t constants[64] = {
        0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
        0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
        0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
        0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
        0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
        0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
        0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
        0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391
    };
    uint32_t state[4] = {0x67452301,0xefcdab89,0x98badcfe,0x10325476};
    size_t len = strlen(name);
    uint32_t words[(DP_ID + 64) / 4] = {0};
    size_t n = ((len + 9 + 63) / 64) * 16;
    for (size_t i = 0; i < len; i++)
        words[i/4] |= (uint32_t)(uint8_t)name[i] << (8*(i%4));
    words[len/4] |= UINT32_C(128) << (8*(len%4));
    words[n-2] = (uint32_t)len * 8;
    for (size_t base = 0; base < n; base += 16) {
        uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
        for (unsigned i = 0; i < 64; i++) {
            uint32_t f, j;
            switch (i / 16) {
            case 0: f = (b & c) | (~b & d); j = i; break;
            case 1: f = (d & b) | (~d & c); j = 5*i + 1; break;
            case 2: f = b ^ c ^ d; j = 3*i + 5; break;
            default: f = c ^ (b | ~d); j = 7*i; break;
            }
            uint32_t t = a + f + constants[i] + words[base + j%16];
            unsigned shift = rotations[i/16][i%4];
            a = d; d = c; c = b;
            b += (t << shift) | (t >> (32 - shift));
        }
        state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    }
    uint64_t halves[2] = {0};
    for (int i = 0; i < 16; i++)
        halves[i/8] = (halves[i/8] << 8) | ((state[i/4] >> (8*(i%4))) & 255);
    return (Xoroshiro){halves[0], halves[1]};
}

// A current noise definition separates the base amplitude from the
// per-octave modifiers. The two independent stacks contribute equal variance.
static int modernNoise(const cJSON *def, NamedNoise *n)
{
    double base = 1;
    const cJSON *amp = field(def, "amplitude_modifiers");
    const cJSON *normalize = field(def, "normalize");
    int legacy = equal(string(normalize), "legacy");
    int scaled = !cJSON_IsFalse(normalize);
    n->modern = 1;
    n->count = 1;
    if (!dpInt(field(def, "base_octave"), -32, 32, &n->first) ||
        (field(def, "octave_count") && !dpInt(field(def, "octave_count"), 1, 32, &n->count)) ||
        (field(def, "base_amplitude") &&
            (!dpNumber(field(def, "base_amplitude"), 1000000, &base) || base < 1e-5f)) ||
        (normalize && !cJSON_IsBool(normalize) && !legacy) ||
        (amp && (!cJSON_IsArray(amp) || (amp->child && cJSON_GetArraySize(amp) != n->count))))
        return 0;

    double persist = scaled ? 0.5 / (1 - ldexp(1.0, -n->count)) : 1;
    double sum = 0, squared = 0;
    int first = n->count, last = -1;
    const cJSON *item = amp ? amp->child : NULL;
    for (int i = 0; i < n->count; i++, persist *= 0.5) {
        double modifier = 1;
        if (item && !dpNumber(item, 1000000, &modifier)) return 0;
        if (item) item = item->next;
        if (!modifier) continue;
        if (i < first) first = i;
        last = i;
        n->amplitudes[i] = base * persist * modifier;
        double magnitude = fabs(n->amplitudes[i]);
        double sigma = 0.2702247831245211 * magnitude;
        sum += magnitude;
        squared += sigma * sigma;
    }
    if (last < 0) return 1;
    double factor = legacy ? base * (5.0/3.0) * (last-first+1) / (last-first+2) :
        (sum / 3.0) / (sqrt(squared) * sqrt(2.0));
    for (int i = 0; i < n->count; i++)
        n->amplitudes[i] = (float)(factor * n->amplitudes[i]);
    return 1;
}

static int legacyNoise(const cJSON *def, NamedNoise *n)
{
    const cJSON *amp = field(def, "amplitudes"), *item;
    n->count = cJSON_GetArraySize(amp);
    if (!dpInt(field(def, "firstOctave"), -16, 0, &n->first) ||
        !cJSON_IsArray(amp) || n->count < 1 || n->count > 16) return 0;
    int i = 0;
    cJSON_ArrayForEach(item, amp) {
        if (!dpNumber(item, 1000, &n->amplitudes[i]) ||
            (n->amplitudes[i] && n->first + i > 0)) return 0;
        i++;
    }
    return 1;
}

int dpNoise(Builder *b, Sampler *s, const char *name)
{
    if (b->climate->legacy && b->dimension == DIM_NETHER) {
        if (vanilla(name, "temperature") || vanilla(name, "nether/temperature"))
            s->builtin = NETHER_TEMPERATURE;
        else if (vanilla(name, "vegetation") || vanilla(name, "nether/vegetation"))
            s->builtin = NETHER_VEGETATION;
        else if (vanilla(name, "offset"))
            s->builtin = ZERO_SHIFT;
        else
            return dpFail(b, "Unsupported legacy Nether climate noise", name);
        return 1;
    }
    if (b->climate->legacy)
        return dpFail(b, "Unsupported legacy climate noise", name);
    Resource *r = dpGet(b, DP_REG_NOISE, name);
    if (!r) {
        static const char *regular[] = {
            "temperature", "vegetation", "continentalness", "erosion", "offset", "ridge"
        };
        static const char *large[] = {
            "temperature_large", "vegetation_large", "continentalness_large", "erosion_large",
            "offset", "ridge"
        };
        for (int i = 0; i < NP_MAX; i++) {
            if (vanilla(name, b->dimension == DIM_OVERWORLD &&
                    (b->pack->flags & LARGE_BIOMES) ? large[i] : regular[i])) {
                s->builtin = i;
                return 1;
            }
        }
        return dpFail(b, "Unknown climate noise", name);
    }
    if (r->compiled) {
        s->custom = r->compiled;
        return 1;
    }
    Climate *c = b->climate;
    if (++c->noiseCount > DP_MAX_NOISES) return dpFail(b, "Too many climate noises", name);
    NamedNoise *noise = dpAlloc(b, 1, sizeof(*noise));
    if (!noise) return 0;
    if (field(r->json, "base_octave")) {
        if (!modernNoise(r->json, noise)) return dpFail(b, "Invalid noise parameters", name);
    } else if (!legacyNoise(r->json, noise)) {
        return dpFail(b, "Invalid noise octave range or amplitudes", name);
    }
    int nonzero = 0;
    for (int i = 0; i < noise->count; i++) nonzero += noise->amplitudes[i] != 0;
    if (nonzero) {
        noise->octaves = dpAlloc(b, nonzero * 2, sizeof(PerlinNoise));
        if (!noise->octaves) return 0;
    }
    noise->salt = nameSalt(r->name);
    noise->next = c->noises;
    c->noises = noise;
    r->compiled = s->custom = noise;
    return 1;
}

// Keep the expanded octave range local to profiles. The regular
// generator has a compact precomputed salt table for vanilla octaves.
static int stack(NamedNoise *n, Xoroshiro *key, OctaveNoise *out, int start)
{
    uint64_t lo = xNextLong(key), hi = xNextLong(key);
    out->octaves = n->octaves + start;
    out->octcnt = 0;
    for (int i = 0; i < n->count; i++) {
        if (!n->amplitudes[i]) continue;
        char id[32];
        snprintf(id, sizeof(id), "octave_%d", n->first+i);
        Xoroshiro source = nameSalt(id);
        source.lo ^= lo;
        source.hi ^= hi;
        PerlinNoise *p = out->octaves + out->octcnt++;
        xPerlinInit(p, &source);
        p->amplitude = n->amplitudes[i];
        p->lacunarity = ldexp(1.0, n->first+i);
    }
    return out->octcnt;
}

static double wrap(double x)
{
    return x - floor(x / 33554432.0 + 0.5) * 33554432.0;
}

static double wrappedOctaves(const OctaveNoise *stack, double x, double y, double z)
{
    double result = 0;
    for (int i = 0; i < stack->octcnt; i++) {
        const PerlinNoise *p = stack->octaves+i;
        double f = p->lacunarity;
        result += p->amplitude * samplePerlin(p, wrap(x*f), wrap(y*f), wrap(z*f), 0, 0);
    }
    return result;
}

// Vanilla climate scales stay within the fast path. Data packs can sample
// much higher frequencies, so wrap each octave before converting to cells.
double dpLegacyNoise(const DoublePerlinNoise *n, double x, double y, double z)
{
    if (fabs(x) < 16000000 && fabs(y) < 16000000 && fabs(z) < 16000000)
        return sampleDoublePerlin(n, x, y, z);
    double f = 337.0/331.0;
    return (wrappedOctaves(&n->octA, x, y, z) +
        wrappedOctaves(&n->octB, x*f, y*f, z*f)) * n->amplitude;
}

double dpModernNoise(const DoublePerlinNoise *n, double x, double y, double z)
{
    double result = 0;
    for (int i = 0; i < n->octA.octcnt; i++) {
        const PerlinNoise *p = n->octA.octaves + i;
        const PerlinNoise *q = n->octB.octaves + i;
        double f = p->lacunarity;
        result += p->amplitude * samplePerlin(p, wrap(x*f), wrap(y*f), wrap(z*f), 0, 0);
        f *= 337.0/331.0;
        result += q->amplitude * samplePerlin(q, wrap(x*f), wrap(y*f), wrap(z*f), 0, 0);
    }
    return result;
}

void dpSeedClimate(DataPack *dp, uint64_t seed)
{
    Xoroshiro rng;
    xSetSeed(&rng, seed);
    uint64_t lo = xNextLong(&rng), hi = xNextLong(&rng);
    int dim = dp->generator.dim;
    // A custom End or Nether router can refer to the Overworld noise keys.
    if (dim != DIM_OVERWORLD) setBiomeSeed(&dp->generator.bn, seed, 0);
    for (NamedNoise *n = dp->source[dim+1].climate->noises; n; n = n->next) {
        if (!n->octaves) continue;
        Xoroshiro key = {lo ^ n->salt.lo, hi ^ n->salt.hi};
        if (n->modern) {
            int offset = stack(n, &key, &n->noise.octA, 0);
            stack(n, &key, &n->noise.octB, offset);
        } else {
            xDoublePerlinInit(&n->noise, &key, n->octaves, n->amplitudes, n->first, n->count, -1);
        }
    }
}
