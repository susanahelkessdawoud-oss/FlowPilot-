# FlowPilot — Algorithms & Data Structures

This document covers every core algorithm and data structure implemented in FlowPilot, with file paths, functions, memory ownership rules, and asymptotic complexity.

---

## 1. Directed Acyclic Graph (Adjacency List)
- **Files:** `include/flowpilot/graph.h`, `engine/core/graph.c`
- **Functions:** `fp_graph_new`, `fp_graph_free`, `fp_graph_add_edge`, `fp_graph_remove_edge`, `fp_graph_has_edge`, `fp_graph_from_workflow`
- **Why Adjacency List?** Workflow dependency graphs are sparse ($E \ll V^2$). Most tasks depend on 0–3 direct prerequisites. An adjacency list uses $O(V + E)$ memory rather than an adjacency matrix's $O(V^2)$, and iterating over outgoing dependents when a task finishes takes $O(\text{out-degree}(u))$ instead of $O(V)$.
- **Storage:** Each task is mapped to an integer vertex index $0 \dots V-1$ via the workflow's hash table. `g->succ[u]` is a dynamically resized array of dependent vertex indices $v$ for directed edges $u \to v$ ("task $u$ must complete before task $v$").
- **Complexity:**
  - Space: $O(V + E)$
  - `fp_graph_add_edge(u, v)`: $O(\text{out-degree}(u))$ for duplicate check + amortized $O(1)$ append
  - `fp_graph_indegrees`: $O(V + E)$

---

## 2. Topological Sorting & Cycle Detection (Kahn's Algorithm)
- **Files:** `engine/core/graph.c` (`fp_graph_toposort`, `fp_graph_find_cycle`, `fp_graph_initial_ready`)
- **Purpose:**
  1. Compute initial task in-degrees (`indeg[v]` = number of unfinished prerequisites).
  2. Identify initially ready tasks (`indeg[v] == 0`).
  3. Produce a valid linear execution ordering.
  4. Detect dependency cycles (`emitted < V` $\implies$ `FP_ECYCLE`).
- **Cycle Reconstruction (`fp_graph_find_cycle`):** Any node remaining un-emitted after Kahn's algorithm has at least one un-emitted predecessor. Walking backward through un-emitted predecessors for at most $V$ steps is guaranteed by the Pigeonhole Principle to revisit a vertex on a cycle, producing an exact human-readable cycle trace (e.g., `dependency cycle: a -> b -> a`).
- **Complexity:** Time $O(V + E)$, auxiliary space $O(V)$.

---

## 3. Critical Path Analysis (DAG Dynamic Programming)
- **Files:** `engine/core/graph.c` (`fp_graph_critical_path`)
- **Algorithm:** Computes topological order $v_1, \dots, v_V$, initializes `best[v] = dur[v]`, and relaxes outgoing edges in topological order:
  $$\text{best}[v] = \max_{(u, v) \in E}(\text{best}[u] + \text{dur}[v])$$
  Parent pointers `prev[v]` reconstruct the longest path.
- **Complexity:** Time $O(V + E)$, Space $O(V)$.
- **Limitation:** Uses user-configured task duration estimates (`estimated_ms`). It represents the theoretical lower bound under infinite concurrency and is **not** a guarantee of actual OS wall-clock runtime (which depends on `max_concurrency`, CPU contention, I/O wait, and retries).

---

## 4. FIFO Ring-Buffer Queue & Binary Max-Heap Priority Queue
- **Files:** `include/flowpilot/queue.h`, `engine/core/queue.c`
- **FIFO Queue (`fp_queue`):** Circular ring buffer (`head`, `len`, `cap`) doubling capacity when full. Push: amortized $O(1)$, Pop: $O(1)$, Space: $O(N)$.
- **Priority Queue (`fp_pq`):** Binary max-heap used by `engine/scheduler/scheduler.c` to dispatch ready tasks by `priority` (highest integer priority runs first). Each entry carries a 64-bit monotonic insertion sequence number `seq` so equal-priority tasks execute in deterministic FIFO order.
  - `fp_pq_push`: $O(\log N)$ sift-up
  - `fp_pq_pop`: $O(\log N)$ sift-down
  - `fp_pq_peek`: $O(1)$

---

## 5. String-Keyed Hash Table (FNV-1a + Separate Chaining)
- **Files:** `include/flowpilot/hashtable.h`, `shared/models/hashtable.c`
- **Algorithm:** 32-bit FNV-1a hash (`offset=2166136261`, `prime=16777619`) with linked-list buckets. Automatically doubles bucket array when load factor exceeds $0.75$.
- **Ownership:** Owns heap copies of string keys; value pointers are borrowed unless a destructor callback is supplied to `fp_ht_free`.
- **Complexity:** Average $O(1)$ lookup/insert/delete (`fp_workflow_task_index`), worst-case $O(N)$, Space $O(N)$.

---

## 6. Explicit 10-State Task State Machine
- **Files:** `include/flowpilot/taskstate.h`, `shared/models/taskstate.c`
- **States:** `PENDING`, `READY`, `STARTING`, `RUNNING`, `RETRY_WAIT`, `SUCCEEDED`, `FAILED`, `CANCELLED`, `SKIPPED`, `TIMED_OUT`.
- **Enforcement:** `fp_task_transition_ok(from, to)` encodes legal transitions via bitmasks. Every state transition inside `engine/scheduler/scheduler.c` asserts `fp_task_transition_ok` and emits an auditable `fp_sched_event`.
