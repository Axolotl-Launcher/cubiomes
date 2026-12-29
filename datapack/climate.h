#ifndef CUBIOMES_DATAPACK_CLIMATE_H_
#define CUBIOMES_DATAPACK_CLIMATE_H_

#include "internal.h"

enum {
    DP_MAX_NODES = 8192, DP_MAX_REFS = 512, DP_MAX_KNOTS = 4096,
    DP_MAX_NOISES = 128
};

typedef enum {
    VALUE, ADD, MUL, MINIMUM, MAXIMUM, CLAMP, RANGE, ABSOLUTE, SQUARE,
    CUBE, HALF_NEG, QUARTER_NEG, SQUEEZE, GRADIENT, SPLINE, SAMPLE,
    SHIFT_X, SHIFT_Z, SHIFT_ALL, FOLDED, OFFSET, DEPTH,
    SUBTRACT, DIVIDE, NEGATE, INTERPOLATE, INTERVAL, Y_COORD, END_ISLANDS,
    OUTER_ISLANDS, SLICE, DISTANCE
} Operation;

typedef struct Expression Expression;
typedef struct {
    float location, derivative;
    Expression *value;
} Knot;

typedef struct NamedNoise {
    struct NamedNoise *next;
    DoublePerlinNoise noise;
    PerlinNoise *octaves;
    Xoroshiro salt;
    double amplitudes[32];
    int first, count, modern;
} NamedNoise;

// Legacy Nether settings use two independent world seed streams.
enum { NETHER_TEMPERATURE = -1, NETHER_VEGETATION = -2, ZERO_SHIFT = -3 };

typedef struct {
    int builtin;
    NamedNoise *custom;
} Sampler;

struct Expression {
    Operation op;
    int cache;
    Expression *a, *b, *c;
    double low, high;
    union {
        Sampler sampler;
        Expression *folded;
        struct { int axis, at; } slice;
        int point[3];
        struct { int count; Knot *points; } spline;
        struct { double from, to; int axis; } gradient;
        struct { double *bounds; Expression **values; int count; } intervals;
    } data;
};

struct Climate {
    Expression *roots[6];
    Expression *standard[10];
    NamedNoise *noises;
    int nodes, refs, knots, noiseCount, legacy;
};

int dpNoise(Builder *b, Sampler *s, const char *name);
double dpLegacyNoise(const DoublePerlinNoise *n, double x, double y, double z);
double dpModernNoise(const DoublePerlinNoise *n, double x, double y, double z);

#endif
