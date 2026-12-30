/*
Simple hash table implemented in C.

Gratuitously horked from https://github.com/benhoyt/ht

How it works: a key is hashed to a starting slot. If another key already
occupies that slot, the following slots are tried in turn (wrapping at the
end). The table is kept at most half full, so an empty slot always exists and
every search terminates.
*/
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Hash Table for details */
#include "detail_table.h"

// Hash table entry (slot may be filled or empty).
typedef struct {
    const char* key;  // key is NULL if this slot is empty
    void* value;
} detail_table_entry;

// Hash table structure: create with detail_table_create, free with detail_table_destroy.
struct detail_table {
    detail_table_entry* entries;  // hash slots
    size_t capacity;    // size of _entries array
    size_t length;      // number of items in hash table
};

#define INITIAL_CAPACITY 16  // must not be zero

detail_table* detail_table_create(void) {
    // Allocate space for hash table struct.
    detail_table* table = malloc(sizeof(detail_table));
    if (table == NULL) {
        return NULL;
    }
    table->length = 0;
    table->capacity = INITIAL_CAPACITY;

    // Allocate (zero'd) space for entry buckets.
    table->entries = calloc(table->capacity, sizeof(detail_table_entry));
    if (table->entries == NULL) {
        free(table); // error, free table before we return!
        return NULL;
    }
    return table;
}

void detail_table_destroy(detail_table* table) {
    // First free allocated keys.
    for (size_t i = 0; i < table->capacity; i++) {
        free((void*)table->entries[i].key);
    }

    // Then free entries array and table itself.
    free(table->entries);
    free(table);
}

// Standard 64-bit FNV-1a constants: the starting hash and the multiplier.
#define FNV_OFFSET 14695981039346656037UL
#define FNV_PRIME 1099511628211UL

// Return 64-bit FNV-1a hash for key (NUL-terminated). See description:
// detail_tabletps://en.wikipedia.org/wiki/Fowler–Noll–Vo_hash_function
static uint64_t hash_key(const char* key) {
    uint64_t hash = FNV_OFFSET;
    for (const char* p = key; *p; p++) {
        hash ^= (uint64_t)(unsigned char)(*p);
        hash *= FNV_PRIME;
    }
    return hash;
}

void* detail_table_get(detail_table* table, const char* key) {
    // AND hash with capacity-1 to ensure it's within entries array.
    uint64_t hash = hash_key(key);
    size_t index = (size_t)(hash & (uint64_t)(table->capacity - 1));

    // Loop till we find an empty entry.
    while (table->entries[index].key != NULL) {
        if (strcmp(key, table->entries[index].key) == 0) {
            // Found key, return value.
            return table->entries[index].value;
        }
        // Key wasn't in this slot, move to next (linear probing).
        index++;
        if (index >= table->capacity) {
            // At end of entries array, wrap around.
            index = 0;
        }
    }
    return NULL;
}

// Internal function to set an entry (without expanding table).
static const char* detail_table_set_entry(detail_table_entry* entries, size_t capacity,
        const char* key, void* value, size_t* plength) {
    // AND hash with capacity-1 to ensure it's within entries array.
    uint64_t hash = hash_key(key);
    size_t index = (size_t)(hash & (uint64_t)(capacity - 1));

    // Loop till we find an empty entry.
    while (entries[index].key != NULL) {
        if (strcmp(key, entries[index].key) == 0) {
            // Found key (it already exists), update value.
            entries[index].value = value;
            return entries[index].key;
        }
        // Key wasn't in this slot, move to next (linear probing).
        index++;
        if (index >= capacity) {
            // At end of entries array, wrap around.
            index = 0;
        }
    }

    // Didn't find key, allocate+copy if needed, then insert it.
    if (plength != NULL) {
        key = strdup(key);
        if (key == NULL) {
            return NULL;
        }
        (*plength)++;
    }
    entries[index].key = (char*)key;
    entries[index].value = value;
    return key;
}

// Expand hash table to twice its current size. Return true on success,
// false if out of memory.
// Capacity stays a power of two (16, 32, ...), which the index masking needs.
// Entries must be re-inserted because their slot depends on the capacity.
static bool detail_table_expand(detail_table* table) {
    // Allocate new entries array.
    size_t new_capacity = table->capacity * 2;
    if (new_capacity < table->capacity) {
        return false;  // overflow (capacity would be too big)
    }
    detail_table_entry* new_entries = calloc(new_capacity, sizeof(detail_table_entry));
    if (new_entries == NULL) {
        return false;
    }

    // Iterate entries, move all non-empty ones to new table's entries.
    for (size_t i = 0; i < table->capacity; i++) {
        detail_table_entry entry = table->entries[i];
        if (entry.key != NULL) {
            // plength is NULL: reuse the existing key copy and leave length alone.
            detail_table_set_entry(new_entries, new_capacity, entry.key,
                         entry.value, NULL);
        }
    }

    // Free old entries array and update this table's details.
    free(table->entries);
    table->entries = new_entries;
    table->capacity = new_capacity;
    return true;
}

const char* detail_table_set(detail_table* table, const char* key, void* value) {
    assert(value != NULL);
    if (value == NULL) {
        return NULL;
    }

    // If length will exceed half of current capacity, expand it.
    if (table->length >= table->capacity / 2) {
        if (!detail_table_expand(table)) {
            return NULL;
        }
    }

    // Set entry and update length.
    return detail_table_set_entry(table->entries, table->capacity, key, value,
                        &table->length);
}

size_t detail_table_length(detail_table* table) {
    return table->length;
}

// Start an iteration at slot 0. Items come out in slot order, which has no
// relation to the order they were inserted in.
detail_tablei detail_table_iterator(detail_table* table) {
    detail_tablei it;
    it._table = table;
    it._index = 0;
    return it;
}

bool detail_table_next(detail_tablei* it) {
    // Loop till we've hit end of entries array.
    detail_table* table = it->_table;
    while (it->_index < table->capacity) {
        size_t i = it->_index;
        it->_index++;
        if (table->entries[i].key != NULL) {
            // Found next non-empty item, update iterator key and value.
            detail_table_entry entry = table->entries[i];
            it->key = entry.key;
            it->value = entry.value;
            return true;
        }
    }
    return false;
}