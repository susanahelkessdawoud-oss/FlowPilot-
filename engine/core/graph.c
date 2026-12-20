#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/graph.h"
#include "flowpilot/util.h"

fp_graph *fp_graph_new(size_t n)
{
    fp_graph *g = calloc(1, sizeof *g);
    if (!g) {
        return NULL;
    }
    g->n = n;
    if (n > 0) {
        g->succ = calloc(n, sizeof *g->succ);
        g->n_succ = calloc(n, sizeof *g->n_succ);
        g->cap_succ = calloc(n, sizeof *g->cap_succ);
        if (!g->succ || !g->n_succ || !g->cap_succ) {
            fp_graph_free(g);
            return NULL;
        }
    }
    return g;
}

void fp_graph_free(fp_graph *g)
{
    if (!g) {
        return;
    }
    for (size_t i = 0; i < g->n; i++) {
        free(g->succ ? g->succ[i] : NULL);
    }
    free(g->succ);
    free(g->n_succ);
    free(g->cap_succ);
    free(g);
}

bool fp_graph_has_edge(const fp_graph *g, size_t from, size_t to)
{
    if (from >= g->n || to >= g->n) {
        return false;
    }
    for (size_t i = 0; i < g->n_succ[from]; i++) {
        if (g->succ[from][i] == to) {
            return true;
        }
    }
    return false;
}

int fp_graph_add_edge(fp_graph *g, size_t from, size_t to)
{
    if (from >= g->n || to >= g->n || from == to) {
        return FP_EINVAL;
    }
    if (fp_graph_has_edge(g, from, to)) {
        return FP_EEXIST;
    }
    if (g->n_succ[from] == g->cap_succ[from]) {
        size_t nc = g->cap_succ[from] ? g->cap_succ[from] * 2 : 4;
        size_t *ns = realloc(g->succ[from], nc * sizeof *ns);
        if (!ns) {
            return FP_ENOMEM;
        }
        g->succ[from] = ns;
        g->cap_succ[from] = nc;
    }
    g->succ[from][g->n_succ[from]++] = to;
    g->edges++;
    return FP_OK;
}

int fp_graph_remove_edge(fp_graph *g, size_t from, size_t to)
{
    if (from >= g->n || to >= g->n) {
        return FP_EINVAL;
    }
    for (size_t i = 0; i < g->n_succ[from]; i++) {
        if (g->succ[from][i] == to) {
            g->succ[from][i] = g->succ[from][--g->n_succ[from]];
            g->edges--;
            return FP_OK;
        }
    }
    return FP_ENOTFOUND;
}

size_t fp_graph_edge_count(const fp_graph *g)
{
    return g->edges;
}

void fp_graph_indegrees(const fp_graph *g, size_t *out)
{
    for (size_t i = 0; i < g->n; i++) {
        out[i] = 0;
    }
    for (size_t u = 0; u < g->n; u++) {
        for (size_t k = 0; k < g->n_succ[u]; k++) {
            out[g->succ[u][k]]++;
        }
    }
}

size_t fp_graph_initial_ready(const fp_graph *g, size_t *out)
{
    size_t *in = malloc((g->n ? g->n : 1) * sizeof *in);
    if (!in) {
        return 0;
    }
    fp_graph_indegrees(g, in);
    size_t c = 0;
    for (size_t i = 0; i < g->n; i++) {
        if (in[i] == 0) {
            out[c++] = i;
        }
    }
    free(in);
    return c;
}

/* Kahn's algorithm; `removed` (optional, size n) marks emitted nodes. */
static int kahn(const fp_graph *g, size_t *order, size_t *n_out, bool *removed)
{
    size_t n = g->n;
    *n_out = 0;
    if (n == 0) {
        return FP_OK;
    }
    size_t *in = malloc(n * sizeof *in);
    size_t *stack = malloc(n * sizeof *stack);
    if (!in || !stack) {
        free(in);
        free(stack);
        return FP_ENOMEM;
    }
    fp_graph_indegrees(g, in);
    size_t head = 0, tail = 0, emitted = 0;
    /* `stack` is used as a FIFO (head/tail) so the order is deterministic by index. */
    for (size_t i = 0; i < n; i++) {
        if (in[i] == 0) {
            stack[tail++] = i;
        }
    }
    while (head < tail) {
        size_t u = stack[head++];
        if (order) {
            order[emitted] = u;
        }
        emitted++;
        if (removed) {
            removed[u] = true;
        }
        for (size_t k = 0; k < g->n_succ[u]; k++) {
            size_t v = g->succ[u][k];
            if (--in[v] == 0) {
                stack[tail++] = v;
            }
        }
    }
    free(in);
    free(stack);
    *n_out = emitted;
    return emitted == n ? FP_OK : FP_ECYCLE;
}

int fp_graph_toposort(const fp_graph *g, size_t *order, size_t *n_out)
{
    return kahn(g, order, n_out, NULL);
}

bool fp_graph_find_cycle(const fp_graph *g, size_t *cycle, size_t *len)
{
    *len = 0;
    if (g->n == 0) {
        return false;
    }
    bool *removed = calloc(g->n, sizeof *removed);
    size_t *pred = malloc(g->n * sizeof *pred);
    size_t *seen_at = malloc(g->n * sizeof *seen_at);
    if (!removed || !pred || !seen_at) {
        free(removed);
        free(pred);
        free(seen_at);
        return false;
    }
    size_t emitted;
    bool found = false;
    if (kahn(g, NULL, &emitted, removed) == FP_ECYCLE) {
        /* Every unremoved node has an unremoved predecessor: walk backwards until a repeat. */
        for (size_t i = 0; i < g->n; i++) {
            pred[i] = (size_t)-1;
            seen_at[i] = (size_t)-1;
        }
        for (size_t u = 0; u < g->n; u++) {
            if (removed[u]) {
                continue;
            }
            for (size_t k = 0; k < g->n_succ[u]; k++) {
                size_t v = g->succ[u][k];
                if (!removed[v]) {
                    pred[v] = u;
                }
            }
        }
        size_t start = 0;
        while (removed[start]) {
            start++;
        }
        size_t cur = start, steps = 0;
        while (seen_at[cur] == (size_t)-1) {
            seen_at[cur] = steps++;
            cur = pred[cur];
        }
        /* cur is on the cycle; collect it following pred, then reverse into edge order */
        size_t c = 0, x = cur;
        do {
            cycle[c++] = x;
            x = pred[x];
        } while (x != cur);
        for (size_t i = 0; i < c / 2; i++) {
            size_t t = cycle[i];
            cycle[i] = cycle[c - 1 - i];
            cycle[c - 1 - i] = t;
        }
        *len = c;
        found = true;
    }
    free(removed);
    free(pred);
    free(seen_at);
    return found;
}

int fp_graph_critical_path(const fp_graph *g, const int64_t *dur, size_t *path, size_t *path_len,
                           int64_t *total)
{
    *path_len = 0;
    *total = 0;
    if (g->n == 0) {
        return FP_OK;
    }
    size_t *order = malloc(g->n * sizeof *order);
    int64_t *best = malloc(g->n * sizeof *best);
    size_t *prev = malloc(g->n * sizeof *prev);
    if (!order || !best || !prev) {
        free(order);
        free(best);
        free(prev);
        return FP_ENOMEM;
    }
    size_t cnt;
    int rc = fp_graph_toposort(g, order, &cnt);
    if (rc != FP_OK) {
        goto out;
    }
    for (size_t i = 0; i < g->n; i++) {
        best[i] = dur[i];
        prev[i] = (size_t)-1;
    }
    for (size_t i = 0; i < cnt; i++) {
        size_t u = order[i];
        for (size_t k = 0; k < g->n_succ[u]; k++) {
            size_t v = g->succ[u][k];
            if (best[u] + dur[v] > best[v]) {
                best[v] = best[u] + dur[v];
                prev[v] = u;
            }
        }
    }
    size_t end = 0;
    for (size_t i = 1; i < g->n; i++) {
        if (best[i] > best[end]) {
            end = i;
        }
    }
    *total = best[end];
    size_t c = 0;
    for (size_t v = end; v != (size_t)-1; v = prev[v]) {
        path[c++] = v;
    }
    for (size_t i = 0; i < c / 2; i++) {
        size_t t = path[i];
        path[i] = path[c - 1 - i];
        path[c - 1 - i] = t;
    }
    *path_len = c;
out:
    free(order);
    free(best);
    free(prev);
    return rc;
}

int fp_graph_from_workflow(const fp_workflow *w, fp_graph **out)
{
    fp_graph *g = fp_graph_new(w->n_tasks);
    if (!g) {
        return FP_ENOMEM;
    }
    for (size_t i = 0; i < w->n_tasks; i++) {
        const fp_task *t = &w->tasks[i];
        for (size_t d = 0; d < t->n_deps; d++) {
            int di = fp_workflow_task_index(w, t->deps[d]);
            if (di < 0) {
                fp_graph_free(g);
                return FP_EINVAL;
            }
            int rc = fp_graph_add_edge(g, (size_t)di, i);
            if (rc != FP_OK && rc != FP_EEXIST) {
                fp_graph_free(g);
                return rc;
            }
        }
    }
    *out = g;
    return FP_OK;
}

int fp_workflow_check(const fp_workflow *w, char *err, size_t errsz)
{
    int rc = fp_workflow_validate(w, err, errsz);
    if (rc != FP_OK) {
        return rc;
    }
    fp_graph *g = NULL;
    rc = fp_graph_from_workflow(w, &g);
    if (rc != FP_OK) {
        fp_set_err(err, errsz, "cannot build dependency graph");
        return rc;
    }
    size_t n_ordered;
    size_t *order = malloc((w->n_tasks ? w->n_tasks : 1) * sizeof *order);
    size_t *cyc = malloc((w->n_tasks ? w->n_tasks : 1) * sizeof *cyc);
    if (!order || !cyc) {
        free(order);
        free(cyc);
        fp_graph_free(g);
        return FP_ENOMEM;
    }
    rc = fp_graph_toposort(g, order, &n_ordered);
    if (rc == FP_ECYCLE) {
        size_t len = 0;
        if (fp_graph_find_cycle(g, cyc, &len) && len > 0) {
            char msg[200] = "dependency cycle: ";
            size_t used = strlen(msg);
            for (size_t i = 0; i <= len && used < sizeof msg - 70; i++) {
                const char *id = w->tasks[cyc[i % len]].id;
                used +=
                    (size_t)snprintf(msg + used, sizeof msg - used, "%s%s", i ? " -> " : "", id);
            }
            fp_set_err(err, errsz, "%s", msg);
        } else {
            fp_set_err(err, errsz, "dependency cycle detected");
        }
    }
    free(order);
    free(cyc);
    fp_graph_free(g);
    return rc;
}
