#include <stdlib.h>
#include <string.h>

#include "flowpilot/err.h"
#include "flowpilot/queue.h"

/* ---------------- FIFO ring buffer ---------------- */
struct fp_queue {
    size_t *buf;
    size_t cap, head, len;
};

fp_queue *fp_queue_new(void)
{
    return calloc(1, sizeof(fp_queue));
}

void fp_queue_free(fp_queue *q)
{
    if (q) {
        free(q->buf);
        free(q);
    }
}

int fp_queue_push(fp_queue *q, size_t item)
{
    if (q->len == q->cap) {
        size_t nc = q->cap ? q->cap * 2 : 16;
        size_t *nb = malloc(nc * sizeof *nb);
        if (!nb) {
            return FP_ENOMEM;
        }
        for (size_t i = 0; i < q->len; i++) {
            nb[i] = q->buf[(q->head + i) % q->cap];
        }
        free(q->buf);
        q->buf = nb;
        q->cap = nc;
        q->head = 0;
    }
    q->buf[(q->head + q->len) % q->cap] = item;
    q->len++;
    return FP_OK;
}

bool fp_queue_pop(fp_queue *q, size_t *item)
{
    if (q->len == 0) {
        return false;
    }
    *item = q->buf[q->head];
    q->head = (q->head + 1) % q->cap;
    q->len--;
    return true;
}

bool fp_queue_empty(const fp_queue *q)
{
    return q->len == 0;
}

size_t fp_queue_size(const fp_queue *q)
{
    return q->len;
}

/* ---------------- priority queue (binary heap) ---------------- */
typedef struct {
    int priority;
    uint64_t seq;
    size_t item;
} pq_node;

struct fp_pq {
    pq_node *heap;
    size_t len, cap;
    uint64_t next_seq;
};

fp_pq *fp_pq_new(void)
{
    return calloc(1, sizeof(fp_pq));
}

void fp_pq_free(fp_pq *q)
{
    if (q) {
        free(q->heap);
        free(q);
    }
}

/* true if a should pop before b */
static bool before(const pq_node *a, const pq_node *b)
{
    if (a->priority != b->priority) {
        return a->priority > b->priority;
    }
    return a->seq < b->seq;
}

int fp_pq_push(fp_pq *q, int priority, size_t item)
{
    if (q->len == q->cap) {
        size_t nc = q->cap ? q->cap * 2 : 16;
        pq_node *nh = realloc(q->heap, nc * sizeof *nh);
        if (!nh) {
            return FP_ENOMEM;
        }
        q->heap = nh;
        q->cap = nc;
    }
    pq_node n = {priority, q->next_seq++, item};
    size_t i = q->len++;
    while (i > 0) {
        size_t p = (i - 1) / 2;
        if (!before(&n, &q->heap[p])) {
            break;
        }
        q->heap[i] = q->heap[p];
        i = p;
    }
    q->heap[i] = n;
    return FP_OK;
}

bool fp_pq_peek(const fp_pq *q, size_t *item)
{
    if (q->len == 0) {
        return false;
    }
    *item = q->heap[0].item;
    return true;
}

bool fp_pq_pop(fp_pq *q, size_t *item)
{
    if (q->len == 0) {
        return false;
    }
    *item = q->heap[0].item;
    pq_node last = q->heap[--q->len];
    size_t i = 0;
    for (;;) {
        size_t l = 2 * i + 1;
        if (l >= q->len) {
            break;
        }
        size_t c = l;
        if (l + 1 < q->len && before(&q->heap[l + 1], &q->heap[l])) {
            c = l + 1;
        }
        if (!before(&q->heap[c], &last)) {
            break;
        }
        q->heap[i] = q->heap[c];
        i = c;
    }
    if (q->len > 0) {
        q->heap[i] = last;
    }
    return true;
}

size_t fp_pq_size(const fp_pq *q)
{
    return q->len;
}
