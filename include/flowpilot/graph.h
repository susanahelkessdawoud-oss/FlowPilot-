#ifndef FP_GRAPH_H
#define FP_GRAPH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "flowpilot/err.h"
#include "flowpilot/model.h"

/* Directed graph stored as an adjacency list: succ[u] lists every v with an
 * edge u -> v, meaning "u must finish before v". Nodes are 0..n-1 (the task
 * index in the workflow). Space O(V+E); add_edge O(deg) (duplicate check);
 * toposort O(V+E).
 * Ownership: the graph owns its arrays. */
typedef struct {
    size_t n;
    size_t **succ;
    size_t *n_succ;
    size_t *cap_succ;
    size_t edges;
} fp_graph;

fp_graph *fp_graph_new(size_t n);
void fp_graph_free(fp_graph *g);
/* FP_EINVAL (range/self-loop), FP_EEXIST (duplicate), FP_ENOMEM. */
int fp_graph_add_edge(fp_graph *g, size_t from, size_t to);
/* FP_ENOTFOUND if absent. */
int fp_graph_remove_edge(fp_graph *g, size_t from, size_t to);
bool fp_graph_has_edge(const fp_graph *g, size_t from, size_t to);
size_t fp_graph_edge_count(const fp_graph *g);

/* out must hold g->n entries. */
void fp_graph_indegrees(const fp_graph *g, size_t *out);
/* Nodes with in-degree 0 (initially ready tasks). Returns the count. */
size_t fp_graph_initial_ready(const fp_graph *g, size_t *out);

/* Kahn's algorithm, O(V+E). order must hold g->n entries (may be NULL when n==0).
 * Returns 0, or FP_ECYCLE with *n_out < g->n (the nodes that could be ordered). */
int fp_graph_toposort(const fp_graph *g, size_t *order, size_t *n_out);
/* If a cycle exists, writes one cycle (node ids, in edge order) and returns true. */
bool fp_graph_find_cycle(const fp_graph *g, size_t *cycle, size_t *len);
/* Longest weighted path by dynamic programming over the topological order.
 * dur[v] is the node weight. path must hold g->n entries. FP_ECYCLE if cyclic. */
int fp_graph_critical_path(const fp_graph *g, const int64_t *dur, size_t *path, size_t *path_len,
                           int64_t *total);

/* Builds the graph from a validated workflow: edge dep -> task. */
int fp_graph_from_workflow(const fp_workflow *w, fp_graph **out);
/* Structural validation + cycle detection with a human-readable message. */
int fp_workflow_check(const fp_workflow *w, char *err, size_t errsz);

#endif
