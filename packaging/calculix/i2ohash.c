/* SPDX-License-Identifier: GPL-2.0-or-later

   The table of SPOOLES that finds a block of the matrix by its two numbers, for ccx.exe on Windows.

   This takes the place of I2Ohash/src/util.c. That file multiplies the two numbers as int. From about
   46,000 blocks on, the product can be too large and turn negative, and the program then writes outside
   of the table. Here the product has 64 bits. The rest works alike: every list is sorted by both numbers.
*/

#include "I2Ohash.h"

#include <stdint.h>

static int Place(const I2Ohash *table, int key1, int key2) {
    const int64_t first = (key1 + 1) % table->nlist;
    const int64_t second = (key2 + 1) % table->nlist;
    return (int)(first * second % table->nlist);
}

static void Stop(const char *function) {
    fprintf(stderr, "\n fatal error in %s\n", function);
    exit(-1);
}

/* The link that points to the first entry which is not before (key1, key2). */
static I2OP **Find(I2Ohash *table, int key1, int key2) {
    I2OP **link = &table->heads[Place(table, key1, key2)];
    while (*link != NULL && ((*link)->value0 < key1 || ((*link)->value0 == key1 && (*link)->value1 < key2))) {
        link = &(*link)->next;
    }
    return link;
}

static int Matches(const I2OP *entry, int key1, int key2) {
    return entry != NULL && entry->value0 == key1 && entry->value1 == key2;
}

void I2Ohash_insert(I2Ohash *table, int key1, int key2, void *value) {
    I2OP *entry;
    I2OP **link;
    if (table == NULL) {
        Stop("I2Ohash_insert: no table");
    }
    if (table->freeI2OP == NULL) {
        I2OP *more;
        if (table->grow <= 0) {
            Stop("I2Ohash_insert: the table is full");
        }
        /* The first entry of each block only links the blocks, so that they can be freed. */
        more = I2OP_init(table->grow + 1, I2OP_FORWARD);
        table->freeI2OP = more + 1;
        more->next = table->baseI2OP;
        table->baseI2OP = more;
    }
    entry = table->freeI2OP;
    table->freeI2OP = entry->next;
    link = Find(table, key1, key2);
    entry->value0 = key1;
    entry->value1 = key2;
    entry->value2 = value;
    entry->next = *link;
    *link = entry;
    table->nitem++;
}

int I2Ohash_locate(I2Ohash *table, int key1, int key2, void **value) {
    I2OP *entry;
    if (table == NULL || value == NULL) {
        Stop("I2Ohash_locate: no table or no place for the value");
    }
    entry = *Find(table, key1, key2);
    if (!Matches(entry, key1, key2)) {
        return 0;
    }
    *value = entry->value2;
    return 1;
}

int I2Ohash_remove(I2Ohash *table, int key1, int key2, void **value) {
    I2OP *entry;
    I2OP **link;
    if (table == NULL || value == NULL) {
        Stop("I2Ohash_remove: no table or no place for the value");
    }
    link = Find(table, key1, key2);
    entry = *link;
    if (!Matches(entry, key1, key2)) {
        return 0;
    }
    *link = entry->next;
    entry->next = table->freeI2OP;
    table->freeI2OP = entry;
    table->nitem--;
    *value = entry->value2;
    return 1;
}

double I2Ohash_measure(I2Ohash *table) {
    double sum = 0.0;
    int list;
    if (table == NULL) {
        Stop("I2Ohash_measure: no table");
    }
    for (list = 0; list < table->nlist; list++) {
        double count = 0.0;
        const I2OP *entry;
        for (entry = table->heads[list]; entry != NULL; entry = entry->next) {
            count++;
        }
        sum += count * count;
    }
    return sqrt(sum) * sqrt((double)table->nlist) / table->nitem;
}
