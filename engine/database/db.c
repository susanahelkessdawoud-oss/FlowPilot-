#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/db.h"
#include "flowpilot/err.h"
#include "flowpilot/protocol.h"
#include "flowpilot/util.h"

struct fp_db {
    sqlite3 *h;
    sqlite3_stmt *st_log;
    sqlite3_stmt *st_sample;
    bool in_tx;
};

/* ------------------------------------------------------------ migrations */
static const char *const MIGRATIONS[] = {
    /* v1 */
    "CREATE TABLE workflows("
    " id INTEGER PRIMARY KEY, name TEXT NOT NULL CHECK(length(name)>0),"
    " description TEXT NOT NULL DEFAULT '', failure_policy TEXT NOT NULL,"
    " fallback_policy TEXT NOT NULL, max_concurrency INTEGER NOT NULL CHECK(max_concurrency>=1),"
    " created_at_ms INTEGER NOT NULL, updated_at_ms INTEGER NOT NULL);"
    "CREATE TABLE tasks("
    " id INTEGER PRIMARY KEY, workflow_id INTEGER NOT NULL REFERENCES workflows(id) ON DELETE "
    "CASCADE,"
    " task_key TEXT NOT NULL, name TEXT NOT NULL, executable TEXT NOT NULL,"
    " args_json TEXT NOT NULL DEFAULT '[]', cwd TEXT NOT NULL DEFAULT '',"
    " env_json TEXT NOT NULL DEFAULT '[]', priority INTEGER NOT NULL DEFAULT 0,"
    " timeout_ms INTEGER NOT NULL DEFAULT 0, retries INTEGER NOT NULL DEFAULT 0,"
    " retry_delay_ms INTEGER NOT NULL DEFAULT 0, backoff INTEGER NOT NULL DEFAULT 0,"
    " estimated_ms INTEGER NOT NULL DEFAULT 0, pos_x REAL NOT NULL DEFAULT 0,"
    " pos_y REAL NOT NULL DEFAULT 0, UNIQUE(workflow_id, task_key));"
    "CREATE TABLE dependencies("
    " workflow_id INTEGER NOT NULL REFERENCES workflows(id) ON DELETE CASCADE,"
    " task_key TEXT NOT NULL, depends_on_key TEXT NOT NULL,"
    " PRIMARY KEY(workflow_id, task_key, depends_on_key), CHECK(task_key<>depends_on_key));"
    "CREATE TABLE executions("
    " id INTEGER PRIMARY KEY, workflow_id INTEGER REFERENCES workflows(id) ON DELETE SET NULL,"
    " workflow_name TEXT NOT NULL, status TEXT NOT NULL, max_concurrency INTEGER NOT NULL,"
    " failure_policy TEXT NOT NULL, started_at_ms INTEGER NOT NULL, ended_at_ms INTEGER,"
    " duration_ms INTEGER);"
    "CREATE TABLE task_executions("
    " id INTEGER PRIMARY KEY, execution_id INTEGER NOT NULL REFERENCES executions(id) ON DELETE "
    "CASCADE,"
    " task_key TEXT NOT NULL, name TEXT NOT NULL, state TEXT NOT NULL,"
    " attempts INTEGER NOT NULL DEFAULT 0, exit_code INTEGER, term_signal INTEGER, error TEXT,"
    " started_at_ms INTEGER, ended_at_ms INTEGER, UNIQUE(execution_id, task_key));"
    "CREATE TABLE execution_attempts("
    " id INTEGER PRIMARY KEY, task_execution_id INTEGER NOT NULL REFERENCES task_executions(id) ON "
    "DELETE CASCADE,"
    " attempt_no INTEGER NOT NULL, pid INTEGER, started_at_ms INTEGER NOT NULL, ended_at_ms "
    "INTEGER,"
    " exit_code INTEGER, term_signal INTEGER, outcome TEXT, error TEXT,"
    " UNIQUE(task_execution_id, attempt_no));"
    "CREATE TABLE logs("
    " id INTEGER PRIMARY KEY, task_execution_id INTEGER NOT NULL REFERENCES task_executions(id) ON "
    "DELETE CASCADE,"
    " attempt_no INTEGER NOT NULL, ts_ms INTEGER NOT NULL,"
    " stream TEXT NOT NULL CHECK(stream IN('stdout','stderr','system')), line TEXT NOT NULL);"
    "CREATE TABLE resource_samples("
    " id INTEGER PRIMARY KEY, task_execution_id INTEGER NOT NULL REFERENCES task_executions(id) ON "
    "DELETE CASCADE,"
    " ts_ms INTEGER NOT NULL, pid INTEGER NOT NULL, cpu_percent REAL, rss_kb INTEGER, vsz_kb "
    "INTEGER,"
    " proc_state TEXT);"
    "CREATE TABLE settings(key TEXT PRIMARY KEY, value TEXT NOT NULL);"
    "CREATE INDEX idx_tasks_wf ON tasks(workflow_id);"
    "CREATE INDEX idx_exec_started ON executions(started_at_ms DESC);"
    "CREATE INDEX idx_te_exec ON task_executions(execution_id);"
    "CREATE INDEX idx_logs_te ON logs(task_execution_id, id);"
    "CREATE INDEX idx_samples_te ON resource_samples(task_execution_id, ts_ms);",
    /* v2 (M1): allow_failure, tri-state retries, skip reason.
     * tasks.retries_inherit=1 means "retries not specified: use the default_retries setting".
     * v1 stored 0 for unspecified and the v1 engine applied default_retries to retries==0, so
     * existing rows with retries=0 become "inherit" (this preserves the v1 behaviour). A v1
     * workflows.failure_policy of RETRY_THEN_APPLY_POLICY / CONTINUE_INDEPENDENT_TASKS is NOT
     * rewritten here: it is mapped (with a warning) when the workflow is loaded. */
    "ALTER TABLE tasks ADD COLUMN allow_failure INTEGER NOT NULL DEFAULT 0 CHECK(allow_failure "
    "IN(0,1));"
    "ALTER TABLE tasks ADD COLUMN retries_inherit INTEGER NOT NULL DEFAULT 0 CHECK(retries_inherit "
    "IN(0,1));"
    "UPDATE tasks SET retries_inherit=1 WHERE retries=0;"
    "ALTER TABLE task_executions ADD COLUMN skip_reason TEXT "
    "CHECK(skip_reason IS NULL OR skip_reason IN('DEPENDENCY_FAILED','PRUNED'));"
    "ALTER TABLE task_executions ADD COLUMN allow_failure INTEGER NOT NULL DEFAULT 0 "
    "CHECK(allow_failure IN(0,1));",
    /* v3 (M3): final per-attempt resource usage from wait4(); NULL = not measured. */
    "ALTER TABLE execution_attempts ADD COLUMN cpu_user_ms INTEGER;"
    "ALTER TABLE execution_attempts ADD COLUMN cpu_sys_ms INTEGER;"
    "ALTER TABLE execution_attempts ADD COLUMN max_rss_kb INTEGER;",
    /* v4 (F-35): per-task setrlimit values, 0 = unchanged. */
    "ALTER TABLE tasks ADD COLUMN rlimit_cpu_s INTEGER NOT NULL DEFAULT 0 CHECK(rlimit_cpu_s>=0);"
    "ALTER TABLE tasks ADD COLUMN rlimit_as_bytes INTEGER NOT NULL DEFAULT 0 "
    "CHECK(rlimit_as_bytes>=0);"
    "ALTER TABLE tasks ADD COLUMN rlimit_nofile INTEGER NOT NULL DEFAULT 0 "
    "CHECK(rlimit_nofile>=0);"};
#define N_BUILTIN (sizeof MIGRATIONS / sizeof MIGRATIONS[0])

/* --------------------------------------------------------------- helpers */
const char *fp_db_errmsg(fp_db *db)
{
    return db && db->h ? sqlite3_errmsg(db->h) : "no database";
}

static int run_sql(fp_db *db, const char *sql)
{
    char *msg = NULL;
    int rc = sqlite3_exec(db->h, sql, NULL, NULL, &msg);
    if (rc != SQLITE_OK) {
        sqlite3_free(msg);
        return FP_EDB;
    }
    return FP_OK;
}

/* One-integer PRAGMA / query helper; returns -1 on failure. */
static int64_t scalar_int(fp_db *db, const char *sql)
{
    sqlite3_stmt *st;
    int64_t v = -1;
    if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            v = sqlite3_column_int64(st, 0);
        }
        sqlite3_finalize(st);
    }
    return v;
}

int fp_db_reclaim_space(fp_db *db)
{
    /* Return free pages to the OS (needs auto_vacuum=INCREMENTAL) and shrink the WAL. */
    int rc = run_sql(db, "PRAGMA incremental_vacuum");
    run_sql(db, "PRAGMA wal_checkpoint(TRUNCATE)");
    return rc;
}

int fp_db_set_max_bytes(fp_db *db, int64_t max_bytes)
{
    int64_t ps = scalar_int(db, "PRAGMA page_size");
    if (ps <= 0 || max_bytes < 0) {
        return FP_EINVAL;
    }
    int64_t pages = max_bytes == 0 ? 1073741823 : max_bytes / ps;
    if (pages < 16) {
        pages = 16; /* below this SQLite cannot even hold the schema */
    }
    char sql[64];
    snprintf(sql, sizeof sql, "PRAGMA max_page_count=%lld", (long long)pages);
    return run_sql(db, sql);
}

static int prep(fp_db *db, const char *sql, sqlite3_stmt **st)
{
    return sqlite3_prepare_v2(db->h, sql, -1, st, NULL) == SQLITE_OK ? FP_OK : FP_EDB;
}

static int tx_begin(fp_db *db)
{
    if (db->in_tx) {
        return FP_OK; /* already inside a caller-managed transaction */
    }
    return run_sql(db, "BEGIN IMMEDIATE");
}

static int tx_end(fp_db *db, int rc, bool owned)
{
    if (!owned) {
        return rc;
    }
    if (rc == FP_OK) {
        if (run_sql(db, "COMMIT") != FP_OK) {
            run_sql(db, "ROLLBACK");
            return FP_EDB;
        }
        return FP_OK;
    }
    run_sql(db, "ROLLBACK");
    return rc;
}

int fp_db_begin(fp_db *db)
{
    int rc = run_sql(db, "BEGIN");
    if (rc == FP_OK) {
        db->in_tx = true;
    }
    return rc;
}

int fp_db_commit(fp_db *db)
{
    if (!db->in_tx) {
        return FP_OK;
    }
    db->in_tx = false;
    return run_sql(db, "COMMIT");
}

static const char *txt(sqlite3_stmt *st, int col)
{
    const unsigned char *t = sqlite3_column_text(st, col);
    return t ? (const char *)t : "";
}

/* ------------------------------------------------------------- open/close */
int fp_db_open_ex(const char *path, const char *const *extra, size_t n_extra, fp_db **out,
                  char *err, size_t errsz)
{
    *out = NULL;
    fp_db *db = calloc(1, sizeof *db);
    if (!db) {
        return FP_ENOMEM;
    }
    if (sqlite3_open_v2(path, &db->h,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        NULL) != SQLITE_OK) {
        fp_set_err(err, errsz, "cannot open database %s: %s", path, fp_db_errmsg(db));
        sqlite3_close(db->h);
        free(db);
        return FP_EDB;
    }
    sqlite3_busy_timeout(db->h, 3000);
    if (run_sql(db, "PRAGMA foreign_keys=ON") != FP_OK) {
        fp_set_err(err, errsz, "cannot enable foreign keys: %s", fp_db_errmsg(db));
        goto fail;
    }
    if (strcmp(path, ":memory:") != 0 && scalar_int(db, "PRAGMA auto_vacuum") != 2) {
        /* OI-4: deleted pages must be returnable to the filesystem. On a new file the pragma
         * applies when the first table is created; an existing database needs a one-time
         * VACUUM to switch mode (all data is preserved). */
        run_sql(db, "PRAGMA auto_vacuum=INCREMENTAL");
        if (scalar_int(db, "SELECT count(*) FROM sqlite_master") > 0) {
            run_sql(db, "VACUUM");
        }
    }
    run_sql(db, "PRAGMA journal_mode=WAL");
    run_sql(db, "PRAGMA synchronous=NORMAL");

    int cur = fp_db_schema_version(db);
    size_t total = N_BUILTIN + n_extra;
    if (cur < 0) {
        fp_set_err(err, errsz, "cannot read schema version: %s", fp_db_errmsg(db));
        goto fail;
    }
    if ((size_t)cur > total) {
        fp_set_err(err, errsz,
                   "database schema version %d is newer than this program supports (%zu)", cur,
                   total);
        goto fail;
    }
    for (size_t v = (size_t)cur; v < total; v++) {
        const char *sql = v < N_BUILTIN ? MIGRATIONS[v] : extra[v - N_BUILTIN];
        char *msg = NULL;
        char verbuf[64];
        snprintf(verbuf, sizeof verbuf, "PRAGMA user_version=%zu", v + 1);
        if (sqlite3_exec(db->h, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK ||
            sqlite3_exec(db->h, sql, NULL, NULL, &msg) != SQLITE_OK ||
            sqlite3_exec(db->h, verbuf, NULL, NULL, NULL) != SQLITE_OK ||
            sqlite3_exec(db->h, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
            fp_set_err(err, errsz, "migration to v%zu failed: %s", v + 1,
                       msg ? msg : fp_db_errmsg(db));
            sqlite3_free(msg);
            sqlite3_exec(db->h, "ROLLBACK", NULL, NULL, NULL);
            goto fail;
        }
    }
    *out = db;
    return FP_OK;
fail:
    sqlite3_close(db->h);
    free(db);
    return FP_EDB;
}

int fp_db_open(const char *path, fp_db **out, char *err, size_t errsz)
{
    return fp_db_open_ex(path, NULL, 0, out, err, errsz);
}

void fp_db_close(fp_db *db)
{
    if (!db) {
        return;
    }
    sqlite3_finalize(db->st_log);
    sqlite3_finalize(db->st_sample);
    sqlite3_close(db->h);
    free(db);
}

int fp_db_schema_version(fp_db *db)
{
    sqlite3_stmt *st;
    if (prep(db, "PRAGMA user_version", &st) != FP_OK) {
        return -1;
    }
    int v = sqlite3_step(st) == SQLITE_ROW ? sqlite3_column_int(st, 0) : -1;
    sqlite3_finalize(st);
    return v;
}

/* ------------------------------------------------------------- workflows */
static char *strv_to_json(char *const *v, size_t n)
{
    JsonBuilder *b = json_builder_new();
    json_builder_begin_array(b);
    for (size_t i = 0; i < n; i++) {
        json_builder_add_string_value(b, v[i]);
    }
    json_builder_end_array(b);
    JsonNode *node = json_builder_get_root(b);
    char *s = fp_json_to_string(node, NULL);
    json_node_unref(node);
    g_object_unref(b);
    return s;
}

static int json_to_strv(const char *text, int (*push)(fp_task *, const char *), fp_task *t)
{
    JsonNode *n = fp_json_parse(text, strlen(text));
    if (!n) {
        return FP_EDB;
    }
    int rc = FP_OK;
    if (JSON_NODE_HOLDS_ARRAY(n)) {
        JsonArray *a = json_node_get_array(n);
        for (guint i = 0; i < json_array_get_length(a) && rc == FP_OK; i++) {
            const char *s = json_array_get_string_element(a, i);
            rc = push(t, s ? s : "");
        }
    }
    json_node_unref(n);
    return rc;
}

static int save_tasks(fp_db *db, const fp_workflow *w)
{
    sqlite3_stmt *ti = NULL, *di = NULL;
    int rc = prep(db,
                  "INSERT INTO tasks(workflow_id,task_key,name,executable,args_json,cwd,env_json,"
                  "priority,timeout_ms,retries,retry_delay_ms,backoff,estimated_ms,pos_x,pos_y,"
                  "allow_failure,retries_inherit,rlimit_cpu_s,rlimit_as_bytes,rlimit_nofile) "
                  "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                  &ti);
    if (rc == FP_OK) {
        rc = prep(db, "INSERT INTO dependencies(workflow_id,task_key,depends_on_key) VALUES(?,?,?)",
                  &di);
    }
    for (size_t i = 0; i < w->n_tasks && rc == FP_OK; i++) {
        const fp_task *t = &w->tasks[i];
        char *args = strv_to_json(t->args, t->n_args);
        char *env = strv_to_json(t->env, t->n_env);
        if (!args || !env) {
            free(args);
            free(env);
            rc = FP_ENOMEM;
            break;
        }
        sqlite3_reset(ti);
        sqlite3_bind_int64(ti, 1, w->id);
        sqlite3_bind_text(ti, 2, t->id, -1, SQLITE_STATIC);
        sqlite3_bind_text(ti, 3, t->name, -1, SQLITE_STATIC);
        sqlite3_bind_text(ti, 4, t->executable, -1, SQLITE_STATIC);
        sqlite3_bind_text(ti, 5, args, -1, SQLITE_STATIC);
        sqlite3_bind_text(ti, 6, t->cwd ? t->cwd : "", -1, SQLITE_STATIC);
        sqlite3_bind_text(ti, 7, env, -1, SQLITE_STATIC);
        sqlite3_bind_int(ti, 8, t->priority);
        sqlite3_bind_int64(ti, 9, t->timeout_ms);
        sqlite3_bind_int(ti, 10, t->retries < 0 ? 0 : t->retries);
        sqlite3_bind_int64(ti, 11, t->retry_delay_ms);
        sqlite3_bind_int(ti, 12, t->backoff ? 1 : 0);
        sqlite3_bind_int64(ti, 13, t->estimated_ms);
        sqlite3_bind_double(ti, 14, t->x);
        sqlite3_bind_double(ti, 15, t->y);
        sqlite3_bind_int(ti, 16, t->allow_failure ? 1 : 0);
        sqlite3_bind_int(ti, 17, t->retries == FP_RETRIES_INHERIT ? 1 : 0);
        sqlite3_bind_int64(ti, 18, t->rlimit_cpu_s);
        sqlite3_bind_int64(ti, 19, t->rlimit_as_bytes);
        sqlite3_bind_int64(ti, 20, t->rlimit_nofile);
        if (sqlite3_step(ti) != SQLITE_DONE) {
            rc = FP_EDB;
        }
        free(args);
        free(env);
        for (size_t d = 0; d < t->n_deps && rc == FP_OK; d++) {
            sqlite3_reset(di);
            sqlite3_bind_int64(di, 1, w->id);
            sqlite3_bind_text(di, 2, t->id, -1, SQLITE_STATIC);
            sqlite3_bind_text(di, 3, t->deps[d], -1, SQLITE_STATIC);
            if (sqlite3_step(di) != SQLITE_DONE) {
                rc = FP_EDB;
            }
        }
    }
    sqlite3_finalize(ti);
    sqlite3_finalize(di);
    return rc;
}

int fp_db_workflow_save(fp_db *db, fp_workflow *w)
{
    bool owned = !db->in_tx;
    int rc = tx_begin(db);
    if (rc != FP_OK) {
        return rc;
    }
    int64_t now = fp_wall_ms();
    sqlite3_stmt *st = NULL;
    if (w->id == 0) {
        rc = prep(db,
                  "INSERT INTO workflows(name,description,failure_policy,fallback_policy,"
                  "max_concurrency,created_at_ms,updated_at_ms) VALUES(?,?,?,?,?,?,?)",
                  &st);
        if (rc == FP_OK) {
            sqlite3_bind_text(st, 1, w->name, -1, SQLITE_STATIC);
            sqlite3_bind_text(st, 2, w->description ? w->description : "", -1, SQLITE_STATIC);
            sqlite3_bind_text(st, 3, fp_policy_name(w->failure_policy), -1, SQLITE_STATIC);
            sqlite3_bind_text(st, 4, "SKIP_DEPENDENTS", -1, SQLITE_STATIC); /* legacy column */
            sqlite3_bind_int(st, 5, w->max_concurrency);
            sqlite3_bind_int64(st, 6, now);
            sqlite3_bind_int64(st, 7, now);
            if (sqlite3_step(st) != SQLITE_DONE) {
                rc = FP_EDB;
            } else {
                w->id = sqlite3_last_insert_rowid(db->h);
            }
        }
    } else {
        rc = prep(db,
                  "UPDATE workflows SET name=?,description=?,failure_policy=?,fallback_policy=?,"
                  "max_concurrency=?,updated_at_ms=? WHERE id=?",
                  &st);
        if (rc == FP_OK) {
            sqlite3_bind_text(st, 1, w->name, -1, SQLITE_STATIC);
            sqlite3_bind_text(st, 2, w->description ? w->description : "", -1, SQLITE_STATIC);
            sqlite3_bind_text(st, 3, fp_policy_name(w->failure_policy), -1, SQLITE_STATIC);
            sqlite3_bind_text(st, 4, "SKIP_DEPENDENTS", -1, SQLITE_STATIC); /* legacy column */
            sqlite3_bind_int(st, 5, w->max_concurrency);
            sqlite3_bind_int64(st, 6, now);
            sqlite3_bind_int64(st, 7, w->id);
            if (sqlite3_step(st) != SQLITE_DONE) {
                rc = FP_EDB;
            } else if (sqlite3_changes(db->h) != 1) {
                rc = FP_ENOTFOUND;
            }
        }
        if (rc == FP_OK) {
            sqlite3_finalize(st);
            st = NULL;
            char sql[96];
            snprintf(sql, sizeof sql,
                     "DELETE FROM dependencies WHERE workflow_id=%lld;"
                     "DELETE FROM tasks WHERE workflow_id=%lld",
                     (long long)w->id, (long long)w->id);
            rc = run_sql(db, sql);
        }
    }
    sqlite3_finalize(st);
    if (rc == FP_OK) {
        rc = save_tasks(db, w);
    }
    return tx_end(db, rc, owned);
}

int fp_db_workflow_load(fp_db *db, int64_t id, fp_workflow **out)
{
    *out = NULL;
    sqlite3_stmt *st;
    int rc = prep(db,
                  "SELECT name,description,failure_policy,fallback_policy,max_concurrency"
                  " FROM workflows WHERE id=?",
                  &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, id);
    if (sqlite3_step(st) != SQLITE_ROW) {
        sqlite3_finalize(st);
        return FP_ENOTFOUND;
    }
    fp_workflow *w = fp_workflow_new();
    if (!w) {
        sqlite3_finalize(st);
        return FP_ENOMEM;
    }
    w->id = id;
    free(w->name);
    free(w->description);
    w->name = fp_strdup(txt(st, 0));
    w->description = fp_strdup(txt(st, 1));
    char perr[160] = "";
    if (fp_workflow_set_policies(w, txt(st, 2), txt(st, 3), perr, sizeof perr) != FP_OK) {
        w->warnings =
            fp_asprintf("%s; using the default policy %s", perr, fp_policy_name(w->failure_policy));
    }
    w->max_concurrency = sqlite3_column_int(st, 4);
    sqlite3_finalize(st);
    if (!w->name || !w->description) {
        fp_workflow_free(w);
        return FP_ENOMEM;
    }

    sqlite3_stmt *ts = NULL, *ds = NULL;
    rc = prep(db,
              "SELECT task_key,name,executable,args_json,cwd,env_json,priority,timeout_ms,retries,"
              "retry_delay_ms,backoff,estimated_ms,pos_x,pos_y,allow_failure,retries_inherit,"
              "rlimit_cpu_s,rlimit_as_bytes,rlimit_nofile FROM tasks WHERE workflow_id=? "
              "ORDER BY id",
              &ts);
    if (rc == FP_OK) {
        rc = prep(db,
                  "SELECT depends_on_key FROM dependencies WHERE workflow_id=? AND task_key=? "
                  "ORDER BY rowid",
                  &ds);
    }
    if (rc == FP_OK) {
        sqlite3_bind_int64(ts, 1, id);
        while (rc == FP_OK && sqlite3_step(ts) == SQLITE_ROW) {
            fp_task t;
            fp_task_init(&t);
            t.id = fp_strdup(txt(ts, 0));
            t.name = fp_strdup(txt(ts, 1));
            t.executable = fp_strdup(txt(ts, 2));
            t.cwd = fp_strdup(txt(ts, 4));
            if (!t.id || !t.name || !t.executable || !t.cwd) {
                rc = FP_ENOMEM;
            }
            if (rc == FP_OK) {
                rc = json_to_strv(txt(ts, 3), fp_task_add_arg, &t);
            }
            if (rc == FP_OK) {
                rc = json_to_strv(txt(ts, 5), fp_task_add_env, &t);
            }
            t.priority = sqlite3_column_int(ts, 6);
            t.timeout_ms = sqlite3_column_int64(ts, 7);
            t.retries = sqlite3_column_int(ts, 15) ? FP_RETRIES_INHERIT : sqlite3_column_int(ts, 8);
            t.allow_failure = sqlite3_column_int(ts, 14) != 0;
            t.retry_delay_ms = sqlite3_column_int64(ts, 9);
            t.backoff = sqlite3_column_int(ts, 10) != 0;
            t.estimated_ms = sqlite3_column_int64(ts, 11);
            t.rlimit_cpu_s = sqlite3_column_int64(ts, 16);
            t.rlimit_as_bytes = sqlite3_column_int64(ts, 17);
            t.rlimit_nofile = sqlite3_column_int64(ts, 18);
            t.x = sqlite3_column_double(ts, 12);
            t.y = sqlite3_column_double(ts, 13);
            if (rc == FP_OK) {
                sqlite3_reset(ds);
                sqlite3_bind_int64(ds, 1, id);
                sqlite3_bind_text(ds, 2, t.id, -1, SQLITE_STATIC);
                while (sqlite3_step(ds) == SQLITE_ROW && rc == FP_OK) {
                    rc = fp_task_add_dep(&t, txt(ds, 0));
                }
            }
            if (rc == FP_OK) {
                rc = fp_workflow_add_task(w, &t);
            }
            fp_task_clear(&t);
        }
    }
    sqlite3_finalize(ts);
    sqlite3_finalize(ds);
    if (rc != FP_OK) {
        fp_workflow_free(w);
        return rc;
    }
    *out = w;
    return FP_OK;
}

int fp_db_workflow_delete(fp_db *db, int64_t id)
{
    sqlite3_stmt *st;
    int rc = prep(db, "DELETE FROM workflows WHERE id=?", &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, id);
    rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
    sqlite3_finalize(st);
    if (rc == FP_OK && sqlite3_changes(db->h) == 0) {
        return FP_ENOTFOUND;
    }
    return rc;
}

int fp_db_workflow_duplicate(fp_db *db, int64_t id, int64_t *new_id)
{
    fp_workflow *w;
    int rc = fp_db_workflow_load(db, id, &w);
    if (rc != FP_OK) {
        return rc;
    }
    char *nn = fp_asprintf("%s (copy)", w->name);
    if (!nn) {
        fp_workflow_free(w);
        return FP_ENOMEM;
    }
    free(w->name);
    w->name = nn;
    w->id = 0;
    rc = fp_db_workflow_save(db, w);
    if (rc == FP_OK) {
        *new_id = w->id;
    }
    fp_workflow_free(w);
    return rc;
}

int fp_db_workflow_list(fp_db *db, JsonNode **out)
{
    sqlite3_stmt *st;
    int rc = prep(db,
                  "SELECT w.id,w.name,w.description,w.updated_at_ms,"
                  "(SELECT COUNT(*) FROM tasks t WHERE t.workflow_id=w.id) FROM workflows w"
                  " ORDER BY w.updated_at_ms DESC, w.id DESC",
                  &st);
    if (rc != FP_OK) {
        return rc;
    }
    JsonArray *arr = json_array_new();
    while (sqlite3_step(st) == SQLITE_ROW) {
        JsonObject *o = json_object_new();
        json_object_set_int_member(o, "id", sqlite3_column_int64(st, 0));
        json_object_set_string_member(o, "name", txt(st, 1));
        json_object_set_string_member(o, "description", txt(st, 2));
        json_object_set_int_member(o, "updated_at_ms", sqlite3_column_int64(st, 3));
        json_object_set_int_member(o, "task_count", sqlite3_column_int64(st, 4));
        json_array_add_object_element(arr, o);
    }
    sqlite3_finalize(st);
    JsonObject *d = json_object_new();
    json_object_set_array_member(d, "workflows", arr);
    *out = fp_json_object_node(d);
    return FP_OK;
}

/* ------------------------------------------------------------ executions */
int fp_db_exec_create(fp_db *db, const fp_workflow *w, int max_conc, int64_t started_ms,
                      int64_t *exec_id, int64_t *te_ids)
{
    bool owned = !db->in_tx;
    int rc = tx_begin(db);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_stmt *st = NULL, *ts = NULL;
    rc = prep(
        db,
        "INSERT INTO executions(workflow_id,workflow_name,status,max_concurrency,failure_policy,"
        "started_at_ms) VALUES(?,?, 'RUNNING', ?,?,?)",
        &st);
    if (rc == FP_OK) {
        if (w->id) {
            sqlite3_bind_int64(st, 1, w->id);
        } else {
            sqlite3_bind_null(st, 1);
        }
        sqlite3_bind_text(st, 2, w->name, -1, SQLITE_STATIC);
        sqlite3_bind_int(st, 3, max_conc);
        sqlite3_bind_text(st, 4, fp_policy_name(w->failure_policy), -1, SQLITE_STATIC);
        sqlite3_bind_int64(st, 5, started_ms);
        rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
        if (rc == FP_OK) {
            *exec_id = sqlite3_last_insert_rowid(db->h);
        }
    }
    sqlite3_finalize(st);
    if (rc == FP_OK) {
        rc = prep(db,
                  "INSERT INTO task_executions(execution_id,task_key,name,state,allow_failure) "
                  "VALUES(?,?,?,'PENDING',?)",
                  &ts);
    }
    for (size_t i = 0; i < w->n_tasks && rc == FP_OK; i++) {
        sqlite3_reset(ts);
        sqlite3_bind_int64(ts, 1, *exec_id);
        sqlite3_bind_text(ts, 2, w->tasks[i].id, -1, SQLITE_STATIC);
        sqlite3_bind_text(ts, 3, w->tasks[i].name, -1, SQLITE_STATIC);
        sqlite3_bind_int(ts, 4, w->tasks[i].allow_failure ? 1 : 0);
        if (sqlite3_step(ts) != SQLITE_DONE) {
            rc = FP_EDB;
        } else {
            te_ids[i] = sqlite3_last_insert_rowid(db->h);
        }
    }
    sqlite3_finalize(ts);
    return tx_end(db, rc, owned);
}

int fp_db_exec_finish(fp_db *db, int64_t exec_id, const char *status, int64_t ended_ms,
                      int64_t duration_ms)
{
    sqlite3_stmt *st;
    int rc = prep(db, "UPDATE executions SET status=?,ended_at_ms=?,duration_ms=? WHERE id=?", &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_text(st, 1, status, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 2, ended_ms);
    sqlite3_bind_int64(st, 3, duration_ms);
    sqlite3_bind_int64(st, 4, exec_id);
    rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
    sqlite3_finalize(st);
    return rc;
}

int fp_db_te_update(fp_db *db, int64_t te_id, const fp_te_update *u)
{
    sqlite3_stmt *st;
    int rc = prep(db,
                  "UPDATE task_executions SET state=?,attempts=?,"
                  "exit_code=CASE WHEN ?=1 THEN ? ELSE exit_code END,"
                  "term_signal=CASE WHEN ?=1 THEN ? ELSE term_signal END,"
                  "error=COALESCE(?,error),"
                  "started_at_ms=CASE WHEN ?>0 THEN ? ELSE started_at_ms END,"
                  "ended_at_ms=CASE WHEN ?>0 THEN ? ELSE ended_at_ms END,"
                  "skip_reason=COALESCE(?,skip_reason) WHERE id=?",
                  &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_text(st, 1, u->state, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 2, u->attempts);
    sqlite3_bind_int(st, 3, u->has_exit ? 1 : 0);
    sqlite3_bind_int(st, 4, u->exit_code);
    sqlite3_bind_int(st, 5, u->has_signal ? 1 : 0);
    sqlite3_bind_int(st, 6, u->term_signal);
    if (u->error) {
        sqlite3_bind_text(st, 7, u->error, -1, SQLITE_STATIC);
    } else {
        sqlite3_bind_null(st, 7);
    }
    sqlite3_bind_int64(st, 8, u->started_at_ms);
    sqlite3_bind_int64(st, 9, u->started_at_ms);
    sqlite3_bind_int64(st, 10, u->ended_at_ms);
    sqlite3_bind_int64(st, 11, u->ended_at_ms);
    if (u->skip_reason) {
        sqlite3_bind_text(st, 12, u->skip_reason, -1, SQLITE_STATIC);
    } else {
        sqlite3_bind_null(st, 12);
    }
    sqlite3_bind_int64(st, 13, te_id);
    rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
    sqlite3_finalize(st);
    return rc;
}

int fp_db_attempt_begin(fp_db *db, int64_t te_id, int attempt_no, int pid, int64_t started_ms)
{
    sqlite3_stmt *st;
    int rc = prep(db,
                  "INSERT INTO execution_attempts(task_execution_id,attempt_no,pid,started_at_ms)"
                  " VALUES(?,?,?,?)",
                  &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, te_id);
    sqlite3_bind_int(st, 2, attempt_no);
    if (pid > 0) {
        sqlite3_bind_int(st, 3, pid);
    } else {
        sqlite3_bind_null(st, 3);
    }
    sqlite3_bind_int64(st, 4, started_ms);
    rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
    sqlite3_finalize(st);
    return rc;
}

int fp_db_attempt_usage(fp_db *db, int64_t te_id, int attempt_no, int64_t cpu_user_ms,
                        int64_t cpu_sys_ms, int64_t max_rss_kb)
{
    sqlite3_stmt *st;
    int rc = prep(db,
                  "UPDATE execution_attempts SET cpu_user_ms=?,cpu_sys_ms=?,max_rss_kb=?"
                  " WHERE task_execution_id=? AND attempt_no=?",
                  &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, cpu_user_ms);
    sqlite3_bind_int64(st, 2, cpu_sys_ms);
    sqlite3_bind_int64(st, 3, max_rss_kb);
    sqlite3_bind_int64(st, 4, te_id);
    sqlite3_bind_int(st, 5, attempt_no);
    rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
    sqlite3_finalize(st);
    return rc;
}

int fp_db_attempt_end(fp_db *db, int64_t te_id, int attempt_no, int64_t ended_ms, bool has_exit,
                      int exit_code, bool has_signal, int term_signal, const char *outcome,
                      const char *error)
{
    sqlite3_stmt *st;
    int rc = prep(
        db,
        "UPDATE execution_attempts SET ended_at_ms=?,exit_code=?,term_signal=?,outcome=?,error=?"
        " WHERE task_execution_id=? AND attempt_no=?",
        &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, ended_ms);
    if (has_exit) {
        sqlite3_bind_int(st, 2, exit_code);
    } else {
        sqlite3_bind_null(st, 2);
    }
    if (has_signal) {
        sqlite3_bind_int(st, 3, term_signal);
    } else {
        sqlite3_bind_null(st, 3);
    }
    sqlite3_bind_text(st, 4, outcome, -1, SQLITE_STATIC);
    if (error) {
        sqlite3_bind_text(st, 5, error, -1, SQLITE_STATIC);
    } else {
        sqlite3_bind_null(st, 5);
    }
    sqlite3_bind_int64(st, 6, te_id);
    sqlite3_bind_int(st, 7, attempt_no);
    rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
    sqlite3_finalize(st);
    return rc;
}

int fp_db_log_insert(fp_db *db, int64_t te_id, int attempt_no, int64_t ts_ms, const char *stream,
                     const char *line)
{
    if (!db->st_log &&
        prep(db,
             "INSERT INTO logs(task_execution_id,attempt_no,ts_ms,stream,line) VALUES(?,?,?,?,?)",
             &db->st_log) != FP_OK) {
        return FP_EDB;
    }
    sqlite3_reset(db->st_log);
    sqlite3_bind_int64(db->st_log, 1, te_id);
    sqlite3_bind_int(db->st_log, 2, attempt_no);
    sqlite3_bind_int64(db->st_log, 3, ts_ms);
    sqlite3_bind_text(db->st_log, 4, stream, -1, SQLITE_STATIC);
    sqlite3_bind_text(db->st_log, 5, line, -1, SQLITE_STATIC);
    int r = sqlite3_step(db->st_log);
    sqlite3_reset(db->st_log);
    return r == SQLITE_DONE ? FP_OK : FP_EDB;
}

int fp_db_sample_insert(fp_db *db, int64_t te_id, int64_t ts_ms, int pid, double cpu, long rss,
                        long vsz, char state)
{
    if (!db->st_sample &&
        prep(db,
             "INSERT INTO "
             "resource_samples(task_execution_id,ts_ms,pid,cpu_percent,rss_kb,vsz_kb,proc_state)"
             " VALUES(?,?,?,?,?,?,?)",
             &db->st_sample) != FP_OK) {
        return FP_EDB;
    }
    char sbuf[2] = {state, '\0'};
    sqlite3_reset(db->st_sample);
    sqlite3_bind_int64(db->st_sample, 1, te_id);
    sqlite3_bind_int64(db->st_sample, 2, ts_ms);
    sqlite3_bind_int(db->st_sample, 3, pid);
    sqlite3_bind_double(db->st_sample, 4, cpu);
    sqlite3_bind_int64(db->st_sample, 5, rss);
    sqlite3_bind_int64(db->st_sample, 6, vsz);
    sqlite3_bind_text(db->st_sample, 7, sbuf, -1, SQLITE_TRANSIENT);
    int r = sqlite3_step(db->st_sample);
    sqlite3_reset(db->st_sample);
    return r == SQLITE_DONE ? FP_OK : FP_EDB;
}

/* --------------------------------------------------------------- queries */
static void set_opt_int(JsonObject *o, const char *k, sqlite3_stmt *st, int col)
{
    if (sqlite3_column_type(st, col) == SQLITE_NULL) {
        json_object_set_null_member(o, k);
    } else {
        json_object_set_int_member(o, k, sqlite3_column_int64(st, col));
    }
}

static JsonObject *exec_row(sqlite3_stmt *st)
{
    JsonObject *e = json_object_new();
    json_object_set_int_member(e, "id", sqlite3_column_int64(st, 0));
    set_opt_int(e, "workflow_id", st, 1);
    json_object_set_string_member(e, "workflow_name", txt(st, 2));
    json_object_set_string_member(e, "status", txt(st, 3));
    json_object_set_int_member(e, "max_concurrency", sqlite3_column_int(st, 4));
    json_object_set_string_member(e, "failure_policy", txt(st, 5));
    json_object_set_int_member(e, "started_at_ms", sqlite3_column_int64(st, 6));
    set_opt_int(e, "ended_at_ms", st, 7);
    set_opt_int(e, "duration_ms", st, 8);
    return e;
}

#define EXEC_COLS                                                                                  \
    "id,workflow_id,workflow_name,status,max_concurrency,failure_policy,started_at_ms,ended_at_"   \
    "ms,duration_ms"

int fp_db_exec_get(fp_db *db, int64_t exec_id, JsonNode **out)
{
    sqlite3_stmt *st;
    int rc = prep(db, "SELECT " EXEC_COLS " FROM executions WHERE id=?", &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, exec_id);
    if (sqlite3_step(st) != SQLITE_ROW) {
        sqlite3_finalize(st);
        return FP_ENOTFOUND;
    }
    JsonObject *d = json_object_new();
    json_object_set_object_member(d, "execution", exec_row(st));
    sqlite3_finalize(st);

    rc = prep(
        db,
        "SELECT "
        "id,task_key,name,state,attempts,exit_code,term_signal,error,started_at_ms,ended_at_ms,"
        "skip_reason,allow_failure FROM task_executions WHERE execution_id=? ORDER BY id",
        &st);
    if (rc != FP_OK) {
        json_object_unref(d);
        return rc;
    }
    sqlite3_bind_int64(st, 1, exec_id);
    JsonArray *tasks = json_array_new();
    while (sqlite3_step(st) == SQLITE_ROW) {
        JsonObject *t = json_object_new();
        json_object_set_int_member(t, "id", sqlite3_column_int64(st, 0));
        json_object_set_string_member(t, "task_key", txt(st, 1));
        json_object_set_string_member(t, "name", txt(st, 2));
        json_object_set_string_member(t, "state", txt(st, 3));
        json_object_set_int_member(t, "attempts", sqlite3_column_int(st, 4));
        set_opt_int(t, "exit_code", st, 5);
        set_opt_int(t, "term_signal", st, 6);
        if (sqlite3_column_type(st, 7) == SQLITE_NULL) {
            json_object_set_null_member(t, "error");
        } else {
            json_object_set_string_member(t, "error", txt(st, 7));
        }
        set_opt_int(t, "started_at_ms", st, 8);
        set_opt_int(t, "ended_at_ms", st, 9);
        if (sqlite3_column_type(st, 10) == SQLITE_NULL) {
            json_object_set_null_member(t, "skip_reason");
        } else {
            json_object_set_string_member(t, "skip_reason", txt(st, 10));
        }
        json_object_set_boolean_member(t, "allow_failure", sqlite3_column_int(st, 11) != 0);
        json_array_add_object_element(tasks, t);
    }
    sqlite3_finalize(st);
    json_object_set_array_member(d, "tasks", tasks);

    /* outcome counts; a failure of an allow_failure task is "tolerated", not fatal */
    rc = prep(
        db,
        "SELECT COALESCE(SUM(state='SUCCEEDED'),0),"
        " COALESCE(SUM(state IN('FAILED','TIMED_OUT') AND allow_failure=0),0),"
        " COALESCE(SUM(state IN('FAILED','TIMED_OUT') AND allow_failure=1),0),"
        " COALESCE(SUM(state='SKIPPED'),0), COALESCE(SUM(state='CANCELLED'),0),"
        " COALESCE(SUM(state NOT IN('SUCCEEDED','FAILED','TIMED_OUT','SKIPPED','CANCELLED')),0)"
        " FROM task_executions WHERE execution_id=?",
        &st);
    if (rc != FP_OK) {
        json_object_unref(d);
        return rc;
    }
    sqlite3_bind_int64(st, 1, exec_id);
    if (sqlite3_step(st) == SQLITE_ROW) {
        JsonObject *sm = json_object_new();
        json_object_set_int_member(sm, "succeeded", sqlite3_column_int64(st, 0));
        json_object_set_int_member(sm, "failed_fatal", sqlite3_column_int64(st, 1));
        json_object_set_int_member(sm, "failed_tolerated", sqlite3_column_int64(st, 2));
        json_object_set_int_member(sm, "skipped", sqlite3_column_int64(st, 3));
        json_object_set_int_member(sm, "cancelled", sqlite3_column_int64(st, 4));
        json_object_set_int_member(sm, "unfinished", sqlite3_column_int64(st, 5));
        json_object_set_object_member(d, "summary", sm);
    }
    sqlite3_finalize(st);
    *out = fp_json_object_node(d);
    return FP_OK;
}

static char *like_escape(const char *s)
{
    size_t n = strlen(s);
    char *o = malloc(n * 2 + 1);
    if (!o) {
        return NULL;
    }
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '%' || s[i] == '_' || s[i] == '\\') {
            o[k++] = '\\';
        }
        o[k++] = s[i];
    }
    o[k] = '\0';
    return o;
}

int fp_db_logs_query(fp_db *db, int64_t exec_id, const char *task_key, const char *stream,
                     const char *search, int64_t after_id, int limit, JsonNode **out)
{
    if (limit <= 0) {
        limit = 1000;
    }
    if (limit > 5000) {
        limit = 5000;
    }
    char *pat = NULL;
    if (search && *search) {
        char *esc = like_escape(search);
        if (!esc) {
            return FP_ENOMEM;
        }
        pat = fp_asprintf("%%%s%%", esc);
        free(esc);
        if (!pat) {
            return FP_ENOMEM;
        }
    }
    sqlite3_stmt *st;
    int rc = prep(db,
                  "SELECT l.id,t.task_key,l.stream,l.ts_ms,l.line,l.attempt_no FROM logs l"
                  " JOIN task_executions t ON t.id=l.task_execution_id"
                  " WHERE t.execution_id=?1 AND l.id>?2"
                  " AND (?3 IS NULL OR t.task_key=?3)"
                  " AND (?4 IS NULL OR l.stream=?4) AND (?5 IS NULL OR l.line LIKE ?5 ESCAPE '\\')"
                  " ORDER BY l.id LIMIT ?6",
                  &st);
    if (rc != FP_OK) {
        free(pat);
        return rc;
    }
    /* unbound parameters stay NULL, which disables the corresponding filter */
    sqlite3_bind_int64(st, 1, exec_id);
    sqlite3_bind_int64(st, 2, after_id);
    if (task_key && *task_key) {
        sqlite3_bind_text(st, 3, task_key, -1, SQLITE_STATIC);
    }
    if (stream && *stream) {
        sqlite3_bind_text(st, 4, stream, -1, SQLITE_STATIC);
    }
    if (pat) {
        sqlite3_bind_text(st, 5, pat, -1, SQLITE_STATIC);
    }
    sqlite3_bind_int(st, 6, limit + 1);
    JsonArray *arr = json_array_new();
    int count = 0;
    bool truncated = false;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (count == limit) {
            truncated = true;
            break;
        }
        JsonObject *o = json_object_new();
        json_object_set_int_member(o, "id", sqlite3_column_int64(st, 0));
        json_object_set_string_member(o, "task_key", txt(st, 1));
        json_object_set_string_member(o, "stream", txt(st, 2));
        json_object_set_int_member(o, "ts_ms", sqlite3_column_int64(st, 3));
        json_object_set_string_member(o, "line", txt(st, 4));
        json_object_set_int_member(o, "attempt", sqlite3_column_int(st, 5));
        json_array_add_object_element(arr, o);
        count++;
    }
    sqlite3_finalize(st);
    free(pat);
    JsonObject *d = json_object_new();
    json_object_set_array_member(d, "logs", arr);
    json_object_set_boolean_member(d, "truncated", truncated);
    *out = fp_json_object_node(d);
    return FP_OK;
}

int fp_db_history(fp_db *db, int limit, int offset, int64_t workflow_id, JsonNode **out)
{
    if (limit <= 0 || limit > 1000) {
        limit = 100;
    }
    if (offset < 0) {
        offset = 0;
    }
    sqlite3_stmt *st;
    int rc = prep(db,
                  "SELECT " EXEC_COLS " FROM executions WHERE (?1=0 OR workflow_id=?1)"
                  " ORDER BY started_at_ms DESC, id DESC LIMIT ?2 OFFSET ?3",
                  &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, workflow_id);
    sqlite3_bind_int(st, 2, limit);
    sqlite3_bind_int(st, 3, offset);
    JsonArray *arr = json_array_new();
    while (sqlite3_step(st) == SQLITE_ROW) {
        json_array_add_object_element(arr, exec_row(st));
    }
    sqlite3_finalize(st);
    JsonObject *d = json_object_new();
    json_object_set_array_member(d, "executions", arr);
    *out = fp_json_object_node(d);
    return FP_OK;
}

static int64_t scalar(fp_db *db, const char *sql)
{
    sqlite3_stmt *st;
    if (prep(db, sql, &st) != FP_OK) {
        return 0;
    }
    int64_t v = sqlite3_step(st) == SQLITE_ROW ? sqlite3_column_int64(st, 0) : 0;
    sqlite3_finalize(st);
    return v;
}

int fp_db_dashboard(fp_db *db, JsonNode **out)
{
    JsonObject *d = json_object_new();
    json_object_set_int_member(d, "workflows", scalar(db, "SELECT COUNT(*) FROM workflows"));
    json_object_set_int_member(d, "executions", scalar(db, "SELECT COUNT(*) FROM executions"));
    json_object_set_int_member(d, "executions_total",
                               scalar(db, "SELECT COUNT(*) FROM executions"));
    json_object_set_int_member(
        d, "interrupted", scalar(db, "SELECT COUNT(*) FROM executions WHERE status='INTERRUPTED'"));
    json_object_set_int_member(
        d, "succeeded", scalar(db, "SELECT COUNT(*) FROM executions WHERE status='SUCCEEDED'"));
    json_object_set_int_member(d, "failed",
                               scalar(db, "SELECT COUNT(*) FROM executions WHERE status='FAILED'"));
    json_object_set_int_member(
        d, "cancelled", scalar(db, "SELECT COUNT(*) FROM executions WHERE status='CANCELLED'"));
    JsonNode *hist;
    int rc = fp_db_history(db, 8, 0, 0, &hist);
    if (rc != FP_OK) {
        json_object_unref(d);
        return rc;
    }
    json_object_set_member(
        d, "recent",
        json_node_copy(json_object_get_member(json_node_get_object(hist), "executions")));
    json_node_unref(hist);
    *out = fp_json_object_node(d);
    return FP_OK;
}

int fp_db_samples_query(fp_db *db, int64_t exec_id, const char *task_key, JsonNode **out)
{
    sqlite3_stmt *st;
    int rc =
        prep(db,
             "SELECT t.task_key,s.ts_ms,s.cpu_percent,s.rss_kb,s.vsz_kb,s.pid,s.proc_state"
             " FROM resource_samples s JOIN task_executions t ON t.id=s.task_execution_id"
             " WHERE t.execution_id=?1 AND (?2 IS NULL OR t.task_key=?2) ORDER BY s.id LIMIT 20000",
             &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, exec_id);
    if (task_key && *task_key) {
        sqlite3_bind_text(st, 2, task_key, -1, SQLITE_STATIC);
    }
    JsonArray *arr = json_array_new();
    while (sqlite3_step(st) == SQLITE_ROW) {
        JsonObject *o = json_object_new();
        json_object_set_string_member(o, "task_key", txt(st, 0));
        json_object_set_int_member(o, "ts_ms", sqlite3_column_int64(st, 1));
        json_object_set_double_member(o, "cpu_percent", sqlite3_column_double(st, 2));
        json_object_set_int_member(o, "rss_kb", sqlite3_column_int64(st, 3));
        json_object_set_int_member(o, "vsz_kb", sqlite3_column_int64(st, 4));
        json_object_set_int_member(o, "pid", sqlite3_column_int(st, 5));
        json_object_set_string_member(o, "state", txt(st, 6));
        json_array_add_object_element(arr, o);
    }
    sqlite3_finalize(st);
    JsonObject *d = json_object_new();
    json_object_set_array_member(d, "samples", arr);
    *out = fp_json_object_node(d);
    return FP_OK;
}

int fp_db_te_attempts(fp_db *db, int64_t exec_id, JsonNode **out)
{
    sqlite3_stmt *st;
    int rc = prep(db,
                  "SELECT t.task_key,a.attempt_no,a.pid,a.started_at_ms,a.ended_at_ms,a.exit_code,"
                  "a.term_signal,a.outcome,a.error,a.cpu_user_ms,a.cpu_sys_ms,a.max_rss_kb FROM "
                  "execution_attempts a"
                  " JOIN task_executions t ON t.id=a.task_execution_id WHERE t.execution_id=?"
                  " ORDER BY a.id",
                  &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, exec_id);
    JsonArray *arr = json_array_new();
    while (sqlite3_step(st) == SQLITE_ROW) {
        JsonObject *o = json_object_new();
        json_object_set_string_member(o, "task_key", txt(st, 0));
        json_object_set_int_member(o, "attempt", sqlite3_column_int(st, 1));
        set_opt_int(o, "pid", st, 2);
        json_object_set_int_member(o, "started_at_ms", sqlite3_column_int64(st, 3));
        set_opt_int(o, "ended_at_ms", st, 4);
        set_opt_int(o, "exit_code", st, 5);
        set_opt_int(o, "term_signal", st, 6);
        json_object_set_string_member(o, "outcome", txt(st, 7));
        json_object_set_string_member(o, "error", txt(st, 8));
        set_opt_int(o, "cpu_user_ms", st, 9);
        set_opt_int(o, "cpu_sys_ms", st, 10);
        set_opt_int(o, "max_rss_kb", st, 11);
        json_array_add_object_element(arr, o);
    }
    sqlite3_finalize(st);
    JsonObject *d = json_object_new();
    json_object_set_array_member(d, "attempts", arr);
    *out = fp_json_object_node(d);
    return FP_OK;
}

/* -------------------------------------------------------------- settings */
int fp_db_setting_get(fp_db *db, const char *key, char **value)
{
    *value = NULL;
    sqlite3_stmt *st;
    int rc = prep(db, "SELECT value FROM settings WHERE key=?", &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
    if (sqlite3_step(st) == SQLITE_ROW) {
        *value = fp_strdup(txt(st, 0));
    }
    sqlite3_finalize(st);
    return FP_OK;
}

int fp_db_setting_set(fp_db *db, const char *key, const char *value)
{
    sqlite3_stmt *st;
    int rc = prep(db,
                  "INSERT INTO settings(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET "
                  "value=excluded.value",
                  &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, value, -1, SQLITE_STATIC);
    rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
    sqlite3_finalize(st);
    return rc;
}

int fp_db_settings_all(fp_db *db, JsonNode **out)
{
    sqlite3_stmt *st;
    int rc = prep(db, "SELECT key,value FROM settings ORDER BY key", &st);
    if (rc != FP_OK) {
        return rc;
    }
    JsonObject *o = json_object_new();
    while (sqlite3_step(st) == SQLITE_ROW) {
        json_object_set_string_member(o, txt(st, 0), txt(st, 1));
    }
    sqlite3_finalize(st);
    *out = fp_json_object_node(o);
    return FP_OK;
}

/* ----------------------------------------------------------- housekeeping */
int fp_db_recover_interrupted(fp_db *db, int *n)
{
    bool owned = !db->in_tx;
    int rc = tx_begin(db);
    if (rc != FP_OK) {
        return rc;
    }
    int64_t now = fp_wall_ms();
    char sql[512];
    snprintf(
        sql, sizeof sql,
        "UPDATE task_executions SET state='CANCELLED', error='engine restarted', ended_at_ms=%lld"
        " WHERE state IN('STARTING','RUNNING','RETRY_WAIT','READY','PENDING') AND execution_id IN"
        " (SELECT id FROM executions WHERE status='RUNNING');",
        (long long)now);
    rc = run_sql(db, sql);
    if (rc == FP_OK) {
        snprintf(sql, sizeof sql,
                 "UPDATE executions SET status='INTERRUPTED', ended_at_ms=%lld, duration_ms=%lld - "
                 "started_at_ms"
                 " WHERE status='RUNNING'",
                 (long long)now, (long long)now);
        rc = run_sql(db, sql);
        if (rc == FP_OK && n) {
            *n = sqlite3_changes(db->h);
        }
    }
    return tx_end(db, rc, owned);
}

int fp_db_prune_log_bytes(fp_db *db, int64_t max_bytes, int *deleted)
{
    if (deleted) {
        *deleted = 0;
    }
    if (max_bytes <= 0) {
        return FP_OK;
    }
    for (int guard = 0; guard < 100000; guard++) {
        sqlite3_stmt *st;
        int rc = prep(db, "SELECT COALESCE(SUM(length(line)),0) FROM logs", &st);
        if (rc != FP_OK) {
            return rc;
        }
        int64_t total = sqlite3_step(st) == SQLITE_ROW ? sqlite3_column_int64(st, 0) : 0;
        sqlite3_finalize(st);
        if (total <= max_bytes) {
            if (deleted && *deleted > 0) {
                fp_db_reclaim_space(db);
            }
            return FP_OK;
        }
        rc = prep(db,
                  "DELETE FROM executions WHERE id=(SELECT id FROM executions WHERE "
                  "status<>'RUNNING' ORDER BY started_at_ms, id LIMIT 1)",
                  &st);
        if (rc != FP_OK) {
            return rc;
        }
        rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
        sqlite3_finalize(st);
        if (rc != FP_OK) {
            return rc;
        }
        if (sqlite3_changes(db->h) == 0) {
            if (deleted && *deleted > 0) {
                fp_db_reclaim_space(db);
            }
            return FP_OK; /* only running executions left */
        }
        if (deleted) {
            (*deleted)++;
        }
    }
    return FP_OK;
}

int fp_db_prune_count(fp_db *db, int max_executions, int *deleted)
{
    if (deleted) {
        *deleted = 0;
    }
    if (max_executions <= 0) {
        return FP_OK;
    }
    sqlite3_stmt *st;
    int rc = prep(db,
                  "DELETE FROM executions WHERE status<>'RUNNING' AND id NOT IN"
                  " (SELECT id FROM executions WHERE status<>'RUNNING'"
                  "  ORDER BY started_at_ms DESC, id DESC LIMIT ?)",
                  &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int(st, 1, max_executions);
    rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
    sqlite3_finalize(st);
    if (rc == FP_OK && deleted) {
        *deleted = sqlite3_changes(db->h);
        if (*deleted > 0) {
            fp_db_reclaim_space(db);
        }
    }
    return rc;
}

int fp_db_prune(fp_db *db, int retention_days, int64_t now_ms, int *deleted)
{
    if (deleted) {
        *deleted = 0;
    }
    if (retention_days <= 0) {
        return FP_OK;
    }
    sqlite3_stmt *st;
    int rc = prep(db, "DELETE FROM executions WHERE status<>'RUNNING' AND started_at_ms<?", &st);
    if (rc != FP_OK) {
        return rc;
    }
    sqlite3_bind_int64(st, 1, now_ms - (int64_t)retention_days * 86400000LL);
    rc = sqlite3_step(st) == SQLITE_DONE ? FP_OK : FP_EDB;
    sqlite3_finalize(st);
    if (rc == FP_OK && deleted) {
        *deleted = sqlite3_changes(db->h);
        if (*deleted > 0) {
            fp_db_reclaim_space(db);
        }
    }
    return rc;
}
