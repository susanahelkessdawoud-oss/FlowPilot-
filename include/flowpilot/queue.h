#ifndef FP_QUEUE_H
#define FP_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* FIFO ring buffer of size_t items (the "ready queue"). push amortised O(1), pop O(1). */
typedef struct fp_queue fp_queue;
fp_queue *fp_queue_new(void);
void fp_queue_free(fp_queue *q);
int fp_queue_push(fp_queue *q, size_t item);
bool fp_queue_pop(fp_queue *q, size_t *item);
bool fp_queue_empty(const fp_queue *q);
size_t fp_queue_size(const fp_queue *q);

/* Priority queue (binary max-heap). Higher priority pops first; ties pop in
 * insertion order (stable) using a monotonically increasing sequence number.
 * push/pop O(log n), space O(n). */
typedef struct fp_pq fp_pq;
fp_pq *fp_pq_new(void);
void fp_pq_free(fp_pq *q);
int fp_pq_push(fp_pq *q, int priority, size_t item);
bool fp_pq_pop(fp_pq *q, size_t *item);
bool fp_pq_peek(const fp_pq *q, size_t *item);
size_t fp_pq_size(const fp_pq *q);

#endif
