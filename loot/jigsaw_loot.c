#include "jigsaw_loot.h"
#include "items.h"
#include "loot_table_parser.h"
#include "../biomes.h"

#include <stdatomic.h>
#include <string.h>

// Keep the upstream LootTableContext layout and generator. Only the small,
// version-specific definitions are generated. Each is expanded at first use.
enum {
    JL_COUNT, JL_DAMAGE, JL_POTION, JL_STEW, JL_SWIFT_SNEAK,
    JL_RANDOM, JL_RANDOM_TAG, JL_LEVELS, JL_LEVELS_TAG
};
typedef struct { int op, a, b; } JlFunction;
typedef struct { int item, weight, first, count; } JlEntry;
typedef struct { int lo, hi, first, count, weights; } JlPool;
typedef struct { const char *name; int mc, first, count; } JlTable;

#include "jigsaw_loot_data.inc"

#define LENGTH(a) (sizeof(a) / sizeof((a)[0]))

static LootTableContext contexts[LENGTH(jl_tables)];
static atomic_int ready[LENGTH(jl_tables)];

static void initFunction(LootFunction *fn, JlFunction spec, const char *name, int mc)
{
    static const MobEffectEntry stew[] = {
        {&MOB_EFFECTS[EFFECT_NIGHT_VISION], 7, 10},
        {&MOB_EFFECTS[EFFECT_BLINDNESS], 5, 7}
    };
    static const char tag[] = "#minecraft:on_random_loot";
    switch (spec.op) {
    case JL_COUNT: create_set_count(fn, spec.a, spec.b); break;
    case JL_DAMAGE: create_set_damage(fn); break;
    case JL_POTION: create_set_potion(fn, &POTIONS[spec.a]); break;
    case JL_STEW: create_set_effect(fn, 2, stew); break;
    case JL_SWIFT_SNEAK: create_enchant_randomly_one_enchant(fn, SWIFT_SNEAK); break;
    case JL_RANDOM:
        create_enchant_randomly(fn, mc, get_item_type(name), 1);
        break;
    case JL_RANDOM_TAG:
        create_enchant_randomly_tag(fn, mc, get_item_type(name), tag, 1);
        break;
    case JL_LEVELS:
        create_enchant_with_levels(fn, mc, name, get_item_type(name), spec.a, spec.b, 1);
        break;
    case JL_LEVELS_TAG:
        create_enchant_with_levels_tag(fn, mc, name, get_item_type(name), spec.a, spec.b, tag, 1);
        break;
    }
}

static void buildTable(int index)
{
    // The generated ranges for different table versions never overlap.
    static LootFunction functions[LENGTH(jl_functions)];
    static LootPool pools[LENGTH(jl_pools)];
    static char *names[LENGTH(jl_entries)];
    static int ids[LENGTH(jl_entries)], local[LENGTH(jl_entries)];
    static int fnIndex[LENGTH(jl_entries)], fnCount[LENGTH(jl_entries)];
    static int zero[LENGTH(jl_entries)], weights[JL_WEIGHTS];

    const JlTable *t = &jl_tables[index];
    int base = jl_pools[t->first].first;
    LootTableContext *ctx = &contexts[index];
    ctx->version = t->mc;
    ctx->pool_count = t->count;
    ctx->loot_pools = pools + t->first;
    ctx->item_names = names + base;
    ctx->global_item_ids = ids + base;
    for (int i = 0; i < t->count; i++) {
        const JlPool *p = &jl_pools[t->first + i];
        LootPool *pool = &ctx->loot_pools[i];
        int start = jl_entries[p->first].first;
        *pool = (LootPool){
            .min_rolls = p->lo, .max_rolls = p->hi,
            .roll_count_function = p->lo == p->hi ? roll_count_constant : roll_count_uniform,
            .entry_count = p->count, .entry_to_item = local + p->first,
            .precomputed_loot = weights + p->weights,
            .entry_conditions_count = zero, .entry_conditions_index = zero,
            .entry_functions_count = fnCount + p->first,
            .entry_functions_index = fnIndex + p->first,
            .loot_functions = functions + start
        };
        for (int j = 0; j < p->count; j++) {
            const JlEntry *e = &jl_entries[p->first + j];
            for (int w = 0; w < e->weight; w++)
                pool->precomputed_loot[pool->total_weight++] = j;
            if (e->item == ITEM_UNKNOWN) {
                pool->entry_to_item[j] = -1;
                continue;
            }
            int id = 0;
            while (id < ctx->item_count && ctx->global_item_ids[id] != e->item)
                id++;
            if (id == ctx->item_count) {
                ctx->global_item_ids[id] = e->item;
                ctx->item_names[id] = (char *)global_id2item_name(e->item, t->mc);
                ctx->item_count++;
            }
            pool->entry_to_item[j] = id;
            pool->entry_functions_index[j] = e->first - start;
            pool->entry_functions_count[j] = e->count;
            for (int k = e->first; k < e->first + e->count; k++)
                initFunction(&functions[k], jl_functions[k], ctx->item_names[id], t->mc);
        }
    }
}

int init_jigsaw_loot_table(const LootTableContext **out, const char *name, int mc)
{
    // Names are ascending, versions descending within each name.
    size_t lo = 0, hi = LENGTH(jl_tables);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (strcmp(jl_tables[mid].name, name) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == LENGTH(jl_tables) || strcmp(jl_tables[lo].name, name))
        return -1;
    for (size_t i = lo; i < LENGTH(jl_tables) && !strcmp(name, jl_tables[i].name); i++) {
        if (mc < jl_tables[i].mc)
            continue;
        if (!atomic_load_explicit(&ready[i], memory_order_acquire)) {
            static atomic_flag lock = ATOMIC_FLAG_INIT;
            while (atomic_flag_test_and_set_explicit(&lock, memory_order_acquire)) {}
            if (!atomic_load_explicit(&ready[i], memory_order_relaxed)) {
                buildTable((int)i);
                atomic_store_explicit(&ready[i], 1, memory_order_release);
            }
            atomic_flag_clear_explicit(&lock, memory_order_release);
        }
        *out = &contexts[i];
        return 1;
    }
    *out = NULL;
    return 0;
}
