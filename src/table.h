/* Insertion-ordered hash table (compact layout, see design).
 * `struct Table` lives in value.h. entries[] holds `entries_cap` slots where
 * entries_cap = index_cap * 2 / 3 (index_cap is 0 or a power of two >= 8);
 * index[] is open addressing (linear probe) of entry numbers, -1 = empty.
 * Deleted entries keep their index slot (as tombstones) until the table is
 * rebuilt, which only happens when table_set needs room. Iterate with:
 *   for (int i = 0; i < t->count; i++) if (!t->entries[i].deleted) ...
 * Never insert into a table while iterating it by index and expecting stable
 * positions across the insert: a rebuild compacts deleted entries. */
#ifndef NYA_TABLE_H
#define NYA_TABLE_H

#include "interp.h"
#include "value.h"

struct Entry {
    Value key;
    Value value;
    uint64_t hash;
    bool deleted;
};

void table_init(Table *t);
void table_free(Interp *I, Table *t);
/* false = error raised (unhashable key). `out` may be NULL. */
bool table_get(Interp *I, Table *t, Value key, Value *out, bool *found);
/* key/value are rooted internally while the table grows. */
bool table_set(Interp *I, Table *t, Value key, Value value);
bool table_delete(Interp *I, Table *t, Value key, bool *found);
/* Fast path for string keys; NULL if absent. */
Value *table_get_str(Table *t, const char *s, size_t len, uint64_t hash);
void table_mark(Interp *I, Table *t);

#endif
