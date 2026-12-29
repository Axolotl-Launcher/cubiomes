#include "climate.h"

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

int dpNoise(Builder *b, Sampler *s, const char *name)
{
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
            if (vanilla(name, (b->pack->flags & LARGE_BIOMES) ? large[i] : regular[i])) {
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
    Climate *c = b->pack->climate;
    if (++c->noiseCount > DP_MAX_NOISES) return dpFail(b, "Too many climate noises", name);
    const cJSON *amp = field(r->json, "amplitudes"), *item;
    int first, count = cJSON_GetArraySize(amp);
    if (!dpInt(field(r->json, "firstOctave"), -16, 0, &first) ||
        !cJSON_IsArray(amp) || count < 1 || count > 16)
        return dpFail(b, "Unsupported noise octave range", name);
    NamedNoise *noise = dpAlloc(b, 1, sizeof(*noise));
    if (!noise) return 0;
    int i = 0, nonzero = 0;
    cJSON_ArrayForEach(item, amp) {
        if (!dpNumber(item, 1000, noise->amplitudes+i))
            return dpFail(b, "Invalid amplitude", name);
        if (noise->amplitudes[i] != 0) {
            if (first + i > 0) return dpFail(b, "Positive noise octave", name);
            nonzero++;
        }
        i++;
    }
    if (nonzero) {
        noise->octaves = dpAlloc(b, nonzero * 2, sizeof(PerlinNoise));
        if (!noise->octaves) return 0;
    }
    noise->salt = nameSalt(r->name);
    noise->first = first;
    noise->count = count;
    noise->next = c->noises;
    c->noises = noise;
    r->compiled = s->custom = noise;
    return 1;
}

void dpSeedClimate(DataPack *dp, uint64_t seed)
{
    Xoroshiro rng;
    xSetSeed(&rng, seed);
    uint64_t lo = xNextLong(&rng), hi = xNextLong(&rng);
    for (NamedNoise *n = dp->climate->noises; n; n = n->next) {
        if (!n->octaves) continue;
        Xoroshiro key = {lo ^ n->salt.lo, hi ^ n->salt.hi};
        xDoublePerlinInit(&n->noise, &key, n->octaves, n->amplitudes, n->first, n->count, -1);
    }
}
