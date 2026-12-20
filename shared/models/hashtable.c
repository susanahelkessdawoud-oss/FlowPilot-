#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/err.h"
#include "flowpilot/hashtable.h"
#include "flowpilot/util.h"

typedef struct entry {
    char *key;
    void *value;
    uint32_t hash;
    struct entry *next;
} entry;

struct fp_ht {
    entry **buckets;
    size_t nbuckets;
    size_t count;
};

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 16777619u;
    }
    return h;
}

fp_ht *fp_ht_new(void)
{
    fp_ht *h = calloc(1, sizeof *h);
    if (!h) {
        return NULL;
    }
    h->nbuckets = 16;
    h->buckets = calloc(h->nbuckets, sizeof *h->buckets);
    if (!h->buckets) {
        free(h);
        return NULL;
    }
    return h;
}

void fp_ht_free(fp_ht *h, void (*free_value)(void *))
{
    if (!h) {
        return;
    }
    for (size_t i = 0; i < h->nbuckets; i++) {
        entry *e = h->buckets[i];
        while (e) {
            entry *n = e->next;
            if (free_value) {
                free_value(e->value);
            }
            free(e->key);
            free(e);
            e = n;
        }
    }
    free(h->buckets);
    free(h);
}

static int grow(fp_ht *h)
{
    size_t nn = h->nbuckets * 2;
    entry **nb = calloc(nn, sizeof *nb);
    if (!nb) {
        return FP_ENOMEM;
    }
    for (size_t i = 0; i < h->nbuckets; i++) {
        entry *e = h->buckets[i];
        while (e) {
            entry *next = e->next;
            size_t idx = e->hash % nn;
            e->next = nb[idx];
            nb[idx] = e;
            e = next;
        }
    }
    free(h->buckets);
    h->buckets = nb;
    h->nbuckets = nn;
    return FP_OK;
}

int fp_ht_put(fp_ht *h, const char *key, void *value)
{
    uint32_t hv = fnv1a(key);
    for (entry *e = h->buckets[hv % h->nbuckets]; e; e = e->next) {
        if (e->hash == hv && strcmp(e->key, key) == 0) {
            e->value = value;
            return FP_OK;
        }
    }
    if ((h->count + 1) * 4 > h->nbuckets * 3 && grow(h) != FP_OK) {
        return FP_ENOMEM;
    }
    entry *e = malloc(sizeof *e);
    if (!e) {
        return FP_ENOMEM;
    }
    e->key = fp_strdup(key);
    if (!e->key) {
        free(e);
        return FP_ENOMEM;
    }
    e->value = value;
    e->hash = hv;
    size_t idx = hv % h->nbuckets;
    e->next = h->buckets[idx];
    h->buckets[idx] = e;
    h->count++;
    return FP_OK;
}

void *fp_ht_get(const fp_ht *h, const char *key)
{
    uint32_t hv = fnv1a(key);
    for (entry *e = h->buckets[hv % h->nbuckets]; e; e = e->next) {
        if (e->hash == hv && strcmp(e->key, key) == 0) {
            return e->value;
        }
    }
    return NULL;
}

void *fp_ht_remove(fp_ht *h, const char *key)
{
    uint32_t hv = fnv1a(key);
    entry **pp = &h->buckets[hv % h->nbuckets];
    while (*pp) {
        entry *e = *pp;
        if (e->hash == hv && strcmp(e->key, key) == 0) {
            void *v = e->value;
            *pp = e->next;
            free(e->key);
            free(e);
            h->count--;
            return v;
        }
        pp = &e->next;
    }
    return NULL;
}

size_t fp_ht_count(const fp_ht *h)
{
    return h->count;
}
