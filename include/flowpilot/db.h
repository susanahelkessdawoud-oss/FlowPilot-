#ifndef FP_DB_H
#define FP_DB_H

#include <json-glib/json-glib.h>
#include <stdbool.h>
#include <stdint.h>

#include "flowpilot/model.h"

/* SQLite persistence (schema: docs/database/SCHEMA.md). All statements are prepared with
 * bound parameters; related writes run in transactions. Functions return FP_OK or a
 * negative FP_E* code (FP_EDB for SQLite failures; fp_db_errmsg gives the detail). */
typedef struct fp_db fp_db;

#define FP_DB_SCHEMA_VERSION 4

/* Opens/creates the database and applies pending migrations. Refuses databases created by
 * a newer FlowPilot (user_version too high). path may be ":memory:". */
int fp_db_open(const char *path, fp_db **out, char *err, size_t errsz);
/* Same, but appends extra migrations after the built-in ones (used by migration tests). */
int fp_db_open_ex(const char *path, const char *const *extra_migrations, size_t n_extra,
                  fp_db **out, char *err, size_t errsz);
void fp_db_close(fp_db *db);
int fp_db_schema_version(fp_db *db);
const char *fp_db_errmsg(fp_db *db);

/* ---- workflows ---- */
/* Inserts (w->id == 0) or replaces (w->id != 0) a workflow with its tasks/dependencies in one
 * transaction. Sets w->id. FP_ENOTFOUND if updating a missing id. */
int fp_db_workflow_save(fp_db *db, fp_workflow *w);
int fp_db_workflow_load(fp_db *db, int64_t id, fp_workflow **out);
int fp_db_workflow_delete(fp_db *db, int64_t id);
int fp_db_workflow_duplicate(fp_db *db, int64_t id, int64_t *new_id);
/* data: {"workflows":[{id,name,description,task_count,updated_at_ms}]} */
int fp_db_workflow_list(fp_db *db, JsonNode **out);

/* ---- executions ---- */
/* Creates the execution and one PENDING task_execution per task in a single transaction.
 * te_ids must hold w->n_tasks entries (indexed like w->tasks). */
int fp_db_exec_create(fp_db *db, const fp_workflow *w, int max_concurrency, int64_t started_ms,
                      int64_t *exec_id, int64_t *te_ids);
int fp_db_exec_finish(fp_db *db, int64_t exec_id, const char *status, int64_t ended_ms,
                      int64_t duration_ms);
typedef struct {
    const char *state;
    int attempts;
    bool has_exit;
    int exit_code;
    bool has_signal;
    int term_signal;
    const char *error;       /* may be NULL */
    int64_t started_at_ms;   /* 0 = leave unchanged */
    int64_t ended_at_ms;     /* 0 = leave unchanged */
    const char *skip_reason; /* SKIPPED only: DEPENDENCY_FAILED / PRUNED; NULL = unchanged */
} fp_te_update;
int fp_db_te_update(fp_db *db, int64_t te_id, const fp_te_update *u);
int fp_db_attempt_begin(fp_db *db, int64_t te_id, int attempt_no, int pid, int64_t started_ms);
int fp_db_attempt_end(fp_db *db, int64_t te_id, int attempt_no, int64_t ended_ms, bool has_exit,
                      int exit_code, bool has_signal, int term_signal, const char *outcome,
                      const char *error);
/* Final resource usage of an attempt (from wait4 rusage); never called when unavailable, so the
 * columns stay NULL rather than fabricated. */
int fp_db_attempt_usage(fp_db *db, int64_t te_id, int attempt_no, int64_t cpu_user_ms,
                        int64_t cpu_sys_ms, int64_t max_rss_kb);
int fp_db_log_insert(fp_db *db, int64_t te_id, int attempt_no, int64_t ts_ms, const char *stream,
                     const char *line);
int fp_db_sample_insert(fp_db *db, int64_t te_id, int64_t ts_ms, int pid, double cpu_percent,
                        long rss_kb, long vsz_kb, char proc_state);
/* Wraps many inserts in one transaction (performance for log bursts). */
int fp_db_begin(fp_db *db);
int fp_db_commit(fp_db *db);

/* ---- queries (return the JSON "data" objects of the IPC protocol) ---- */
int fp_db_exec_get(fp_db *db, int64_t exec_id, JsonNode **out);
int fp_db_logs_query(fp_db *db, int64_t exec_id, const char *task_key, const char *stream,
                     const char *search, int64_t after_id, int limit, JsonNode **out);
int fp_db_history(fp_db *db, int limit, int offset, int64_t workflow_id, JsonNode **out);
int fp_db_dashboard(fp_db *db, JsonNode **out);
int fp_db_samples_query(fp_db *db, int64_t exec_id, const char *task_key, JsonNode **out);
int fp_db_te_attempts(fp_db *db, int64_t exec_id, JsonNode **out);

/* ---- settings ---- */
int fp_db_setting_get(fp_db *db, const char *key, char **value /* malloc'd or NULL */);
int fp_db_setting_set(fp_db *db, const char *key, const char *value);
int fp_db_settings_all(fp_db *db, JsonNode **out);

/* ---- housekeeping ---- */
/* Marks executions left RUNNING by a crashed engine as FAILED. *n = how many. */
int fp_db_recover_interrupted(fp_db *db, int *n);
int fp_db_prune(fp_db *db, int retention_days, int64_t now_ms, int *deleted);
/* Keeps the newest max_executions finished executions (RUNNING ones are never deleted);
 * max_executions <= 0 keeps everything. */
/* Returns free pages to the filesystem (incremental vacuum) and truncates the WAL.
 * The database is created/converted with auto_vacuum=INCREMENTAL at open. */
int fp_db_reclaim_space(fp_db *db);
/* Hard ceiling for the database file: PRAGMA max_page_count = bytes / page_size (per
 * connection). 0 = effectively unlimited. Inserts beyond it fail with FP_EDB (SQLITE_FULL);
 * the database stays consistent and usable, and pruning + reclaim frees room again. */
int fp_db_set_max_bytes(fp_db *db, int64_t max_bytes);
/* Deletes the oldest finished executions until the stored log text is <= max_bytes
 * (RUNNING ones are never deleted); max_bytes <= 0 = unlimited. */
int fp_db_prune_log_bytes(fp_db *db, int64_t max_bytes, int *deleted);
int fp_db_prune_count(fp_db *db, int max_executions, int *deleted);

#endif
