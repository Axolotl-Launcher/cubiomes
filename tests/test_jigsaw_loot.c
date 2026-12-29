#include "testing.h"
#include "../biomes.h"
#include "../loot/items.h"
#include "../loot/loot_tables.h"

// Unshuffled Java Edition 26.4 rolls with loot seed 1278931.
static const struct {
    const char *name;
    int firstVersion, rolls, item, count;
} tables[] = {
    {"chests/ancient_city", MC_1_19_2, 6, ITEM_ECHO_SHARD, 2},
    {"chests/ancient_city_ice_box", MC_1_19_2, 4, ITEM_SUSPICIOUS_STEW, 3},
    {"chests/bastion_bridge", MC_1_16_1, 5, ITEM_LODESTONE, 1},
    {"chests/bastion_hoglin_stable", MC_1_16_1, 6, ITEM_NETHERITE_SCRAP, 1},
    {"chests/bastion_other", MC_1_16_1, 6, ITEM_CROSSBOW, 1},
    {"chests/bastion_treasure", MC_1_16_1, 8, ITEM_NETHERITE_INGOT, 1},
    {"chests/trial_chambers/corridor", MC_1_21_1, 2, ITEM_BAMBOO_PLANKS, 5},
    {"chests/trial_chambers/entrance", MC_1_21_1, 2, ITEM_TRIAL_KEY, 1},
    {"chests/trial_chambers/intersection", MC_1_21_1, 2, ITEM_DIAMOND, 2},
    {"chests/trial_chambers/intersection_barrel", MC_1_21_1, 2, ITEM_GOLDEN_AXE, 1},
    {"chests/trial_chambers/supply", MC_1_21_1, 4, ITEM_ARROW, 9},
    {"chests/village/village_armorer", MC_1_14, 2, ITEM_EMERALD, 1},
    {"chests/village/village_butcher", MC_1_14, 2, ITEM_MUTTON, 2},
    {"chests/village/village_cartographer", MC_1_14, 2, ITEM_PAPER, 3},
    {"chests/village/village_desert_house", MC_1_14, 4, ITEM_CLAY_BALL, 1},
    {"chests/village/village_fisher", MC_1_14, 2, ITEM_WHEAT_SEEDS, 2},
    {"chests/village/village_fletcher", MC_1_14, 2, ITEM_FEATHER, 2},
    {"chests/village/village_mason", MC_1_14, 2, ITEM_STONE_BRICKS, 1},
    {"chests/village/village_plains_house", MC_1_14, 5, ITEM_BREAD, 3},
    {"chests/village/village_savanna_house", MC_1_14, 5, ITEM_WHEAT_SEEDS, 3},
    {"chests/village/village_shepherd", MC_1_14, 2, ITEM_WHITE_WOOL, 5},
    {"chests/village/village_snowy_house", MC_1_14, 5, ITEM_BEETROOT_SEEDS, 3},
    {"chests/village/village_taiga_house", MC_1_14, 4, ITEM_IRON_NUGGET, 3},
    {"chests/village/village_tannery", MC_1_14, 3, ITEM_EMERALD, 3},
    {"chests/village/village_temple", MC_1_14, 4, ITEM_ROTTEN_FLESH, 3},
    {"chests/village/village_toolsmith", MC_1_14, 4, ITEM_IRON_PICKAXE, 1},
    {"chests/village/village_weaponsmith", MC_1_14, 4, ITEM_GOLD_INGOT, 2},
    {"chests/woodland_mansion", MC_1_13, 7, ITEM_LEAD, 1},
    {"dispensers/trial_chambers/chamber", MC_1_21_1, 1, ITEM_WATER_BUCKET, 1},
    {"dispensers/trial_chambers/corridor", MC_1_21_1, 1, ITEM_ARROW, 5},
    {"dispensers/trial_chambers/water", MC_1_21_1, 1, ITEM_WATER_BUCKET, 1},
    {"pots/trial_chambers/corridor", MC_1_21_1, 1, ITEM_EMERALD, 1},
    {"archaeology/trail_ruins_common", MC_1_20, 1, ITEM_WHITE_DYE, 1},
    {"archaeology/trail_ruins_rare", MC_1_20, 1, ITEM_WAYFINDER_ARMOR_TRIM_SMITHING_TEMPLATE, 1},
};

int main(void)
{
    int ret = 0;
    const LootTableContext *ctx;
    LootTableState state = {0};
    set_loot_prng_type(&state, JAVA_RANDOM);
    for (size_t i = 0; i < sizeof(tables) / sizeof(*tables); i++) {
        const char *name = tables[i].name;
        int before = ret;
        ASSERT_TRUE(ret, !init_loot_table_name(&ctx, name, tables[i].firstVersion - 1));
        for (int mc = tables[i].firstVersion; mc <= MC_26_4; mc++) {
            if (!init_loot_table_name(&ctx, name, mc) || !ctx) {
                ASSERTION_FAILED;
                ret++;
                continue;
            }
            for (int j = 0; j < ctx->item_count; j++) {
                int id = get_global_item_id(ctx, j);
                ASSERT_NEQ(ret, id, ITEM_UNKNOWN);
                ASSERT_EQ(ret, item_name2global_id(get_item_name(ctx, j)), id);
            }
            set_loot_seed(&state, 1278931);
            generate_loot(ctx, &state);
            if (mc == MC_26_4) {
                ASSERT_EQ(ret, state.generated_item_count, tables[i].rolls);
                ASSERT_EQ(ret, get_global_item_id(ctx, state.generated_items[0].item), tables[i].item);
                ASSERT_EQ(ret, state.generated_items[0].count, tables[i].count);
            }
        }
        if (ret != before)
            printf("Loot table mismatch for %s\n", name);
    }
    ASSERT_NONZERO(ret, init_loot_table_name(&ctx, "chests/ancient_city", MC_26_4));
    set_loot_seed(&state, 5115724);
    generate_loot(ctx, &state);
    ASSERT_EQ(ret, state.generated_item_count, 5);
    ItemStack book = state.generated_items[3];
    ASSERT_EQ(ret, get_global_item_id(ctx, book.item), ITEM_BOOK);
    ASSERT_EQ(ret, book.enchantment_count, 1);
    ASSERT_EQ(ret, book.enchantments[0].enchantment, SWIFT_SNEAK);
    ASSERT_EQ(ret, book.enchantments[0].level, 2);
    return ret != 0;
}
