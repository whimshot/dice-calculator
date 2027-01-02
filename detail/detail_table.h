/*
Simple hash table implemented in C.

Gratuitously horked from https://github.com/benhoyt/ht

Maps NUL-terminated string keys to void* values using open addressing with
linear probing. The table copies and owns its keys; values are only stored as
pointers, so whoever allocated them must free them.

It is compiled into the firmware, but nothing else in the project calls it yet.
*/

#ifndef _DETAIL_TABLE_H
#define _DETAIL_TABLE_H

#include <stdbool.h>
#include <stddef.h>

// Hash table structure: create with detail_table_create, free with detail_table_destroy.
typedef struct detail_table detail_table;

// Create hash table and return pointer to it, or NULL if out of memory.
detail_table* detail_table_create(void);

// Free memory allocated for hash table, including allocated keys.
void detail_table_destroy(detail_table* table);

// Get item with given key (NUL-terminated) from hash table. Return
// value (which was set with detail_table_set), or NULL if key not found.
void* detail_table_get(detail_table* table, const char* key);

// Set item with given key (NUL-terminated) to value (which must not
// be NULL). If not already present in table, key is copied to newly
// allocated memory (keys are freed automatically when detail_table_destroy is
// called). Return address of copied key, or NULL if out of memory.
const char* detail_table_set(detail_table* table, const char* key, void* value);

// Return number of items in hash table.
size_t detail_table_length(detail_table* table);

// Hash table iterator: create with detail_table_iterator, iterate with detail_table_next.
typedef struct {
    const char* key;  // current key
    void* value;      // current value

    // Don't use these fields directly.
    detail_table* _table;       // reference to hash table being iterated
    size_t _index;    // current index into detail_table._entries
} detail_tablei;

// Return new hash table iterator (for use with detail_table_next).
detail_tablei detail_table_iterator(detail_table* table);

// Move iterator to next item in hash table, update iterator's key
// and value to current item, and return true. If there are no more
// items, return false. Don't call detail_table_set during iteration.
bool detail_table_next(detail_tablei* it);

#endif // _DETAIL_TABLE_H