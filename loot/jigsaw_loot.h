#ifndef CUBIOMES_JIGSAW_LOOT_H_
#define CUBIOMES_JIGSAW_LOOT_H_

#include "loot_table_context.h"

// Private extension of init_loot_table_name. Returns -1 for unrelated names.
int init_jigsaw_loot_table(const LootTableContext **out, const char *name, int mc);

#endif
