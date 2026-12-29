#include "internal.h"
#include <limits.h>

// Keep the directory used while indexing an archive identical to the one
// used while compiling its snapshot. Drop the plural name with pre-1.21 packs.
const char *getDataPackTemplateDirectory(int mc)
{
    if (mc < MC_1_18 || mc > MC_NEWEST) return NULL;
    return mc < MC_1_21_1 ? "structures" : "structure";
}

typedef struct { int major, minor; } Format;

static int before(Format a, Format b)
{
    return a.major < b.major || (a.major == b.major && a.minor < b.minor);
}

// Some patches share a generator but use different pack formats. Overlays
// were introduced in 1.20.2, so earlier releases need no format lookup.
static Format dataFormat(int release)
{
    static const struct { int release; Format format; } changes[] = {
        {260400, {129, 0}}, {260300, {121, 0}}, {260200, {107, 1}},
        {260100, {101, 1}}, {12111, {94, 1}}, {12109, {88, 0}},
        {12107, {81, 0}}, {12106, {80, 0}}, {12105, {71, 0}},
        {12104, {61, 0}}, {12102, {57, 0}}, {12100, {48, 0}},
        {12005, {41, 0}}, {12003, {26, 0}}, {12002, {18, 0}},
    };
    for (size_t i = 0; i < sizeof(changes) / sizeof(*changes); i++)
        if (release >= changes[i].release) return changes[i].format;
    return (Format){0, 0};
}

static int bound(const cJSON *v, int upper, Format *out)
{
    out->minor = upper ? INT_MAX : 0;
    if (!cJSON_IsArray(v)) return dpInt(v, 0, INT_MAX, &out->major);
    const cJSON *major = v->child;
    if (!dpInt(major, 0, INT_MAX, &out->major)) return 0;
    const cJSON *minor = major->next;
    return !minor || (!minor->next && dpInt(minor, 0, INT_MAX, &out->minor));
}

// pack.mcmeta before 1.21.9 stores a number, a pair of bounds or an
// inclusive range under "formats". Retire this reader with those releases.
static int range(const cJSON *v, Format *min, Format *max)
{
    const cJSON *lo = v, *hi = v;
    if (cJSON_IsArray(v)) {
        if (cJSON_GetArraySize(v) != 2) return 0;
        lo = v->child;
        hi = lo->next;
    } else if (cJSON_IsObject(v)) {
        lo = field(v, "min_inclusive");
        hi = field(v, "max_inclusive");
    }
    return bound(lo, 0, min) && bound(hi, 1, max);
}

int isDataPackOverlayActive(int release, const cJSON *entry)
{
    if (release < 11800) return -1;
    if (release < 12002) return 0;
    if (!cJSON_IsObject(entry)) return -1;
    const cJSON *lo = field(entry, "min_format");
    const cJSON *hi = field(entry, "max_format");
    const cJSON *formats = field(entry, "formats");
    Format min, max;
    if (formats && (release < 12109 || (!lo && !hi))) {
        if (!range(formats, &min, &max)) return -1;
    } else if (!bound(lo, 0, &min) || !bound(hi, 1, &max)) {
        return -1;
    }
    if (before(max, min)) return -1;
    Format version = dataFormat(release);
    return !before(version, min) && !before(max, version);
}
