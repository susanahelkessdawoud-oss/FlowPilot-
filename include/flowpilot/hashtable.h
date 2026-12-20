#ifndef FP_HASHTABLE_H
#define FP_HASHTABLE_H

#include <stddef.h>

/* String-keyed hash table (separate chaining, FNV-1a, doubles at load factor 0.75).
 * Ownership: the table owns copies of keys. Values are borrowed unless a value
 * destructor is passed to fp_ht_free. Average O(1) put/get/remove; O(n) space. */
typedef struct fp_ht fp_ht;

fp_ht *fp_ht_new(void);
void fp_ht_free(fp_ht *h, void (*free_value)(void *));
/* Inserts or replaces. Returns 0 or FP_ENOMEM. */
int fp_ht_put(fp_ht *h, const char *key, void *value);
void *fp_ht_get(const fp_ht *h, const char *key);
/* Removes the key and returns its value (NULL if absent). */
void *fp_ht_remove(fp_ht *h, const char *key);
size_t fp_ht_count(const fp_ht *h);

#endif
