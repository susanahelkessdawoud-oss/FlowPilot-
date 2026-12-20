# FlowPilot database design (SQLite3)

Versioning: `PRAGMA user_version` holds the schema version; the migration code in `engine/database/db.c` applies steps in one transaction each. `PRAGMA foreign_keys=ON`, `journal_mode=WAL`.

## Schema v1 (original; applied first, kept verbatim for upgrades)
```sql
CREATE TABLE workflows(
  id INTEGER PRIMARY KEY, name TEXT NOT NULL CHECK(length(name)>0), description TEXT NOT NULL DEFAULT '',
  failure_policy TEXT NOT NULL, fallback_policy TEXT NOT NULL, max_concurrency INTEGER NOT NULL CHECK(max_concurrency>=1),
  created_at_ms INTEGER NOT NULL, updated_at_ms INTEGER NOT NULL);
CREATE TABLE tasks(
  id INTEGER PRIMARY KEY, workflow_id INTEGER NOT NULL REFERENCES workflows(id) ON DELETE CASCADE,
  task_key TEXT NOT NULL, name TEXT NOT NULL, executable TEXT NOT NULL, args_json TEXT NOT NULL DEFAULT '[]',
  cwd TEXT NOT NULL DEFAULT '', env_json TEXT NOT NULL DEFAULT '[]', priority INTEGER NOT NULL DEFAULT 0,
  timeout_ms INTEGER NOT NULL DEFAULT 0, retries INTEGER NOT NULL DEFAULT 0, retry_delay_ms INTEGER NOT NULL DEFAULT 0,
  backoff INTEGER NOT NULL DEFAULT 0, estimated_ms INTEGER NOT NULL DEFAULT 0, pos_x REAL NOT NULL DEFAULT 0, pos_y REAL NOT NULL DEFAULT 0,
  UNIQUE(workflow_id, task_key));
CREATE TABLE dependencies(
  workflow_id INTEGER NOT NULL REFERENCES workflows(id) ON DELETE CASCADE,
  task_key TEXT NOT NULL, depends_on_key TEXT NOT NULL,
  PRIMARY KEY(workflow_id, task_key, depends_on_key), CHECK(task_key<>depends_on_key));
CREATE TABLE executions(
  id INTEGER PRIMARY KEY, workflow_id INTEGER REFERENCES workflows(id) ON DELETE SET NULL,
  workflow_name TEXT NOT NULL, status TEXT NOT NULL, max_concurrency INTEGER NOT NULL, failure_policy TEXT NOT NULL,
  started_at_ms INTEGER NOT NULL, ended_at_ms INTEGER, duration_ms INTEGER);
CREATE TABLE task_executions(
  id INTEGER PRIMARY KEY, execution_id INTEGER NOT NULL REFERENCES executions(id) ON DELETE CASCADE,
  task_key TEXT NOT NULL, name TEXT NOT NULL, state TEXT NOT NULL, attempts INTEGER NOT NULL DEFAULT 0,
  exit_code INTEGER, term_signal INTEGER, error TEXT, started_at_ms INTEGER, ended_at_ms INTEGER,
  UNIQUE(execution_id, task_key));
CREATE TABLE execution_attempts(
  id INTEGER PRIMARY KEY, task_execution_id INTEGER NOT NULL REFERENCES task_executions(id) ON DELETE CASCADE,
  attempt_no INTEGER NOT NULL, pid INTEGER, started_at_ms INTEGER NOT NULL, ended_at_ms INTEGER,
  exit_code INTEGER, term_signal INTEGER, outcome TEXT, error TEXT, UNIQUE(task_execution_id, attempt_no));
CREATE TABLE logs(
  id INTEGER PRIMARY KEY, task_execution_id INTEGER NOT NULL REFERENCES task_executions(id) ON DELETE CASCADE,
  attempt_no INTEGER NOT NULL, ts_ms INTEGER NOT NULL, stream TEXT NOT NULL CHECK(stream IN('stdout','stderr','system')), line TEXT NOT NULL);
CREATE TABLE resource_samples(
  id INTEGER PRIMARY KEY, task_execution_id INTEGER NOT NULL REFERENCES task_executions(id) ON DELETE CASCADE,
  ts_ms INTEGER NOT NULL, pid INTEGER NOT NULL, cpu_percent REAL, rss_kb INTEGER, vsz_kb INTEGER, proc_state TEXT);
CREATE TABLE settings(key TEXT PRIMARY KEY, value TEXT NOT NULL);
CREATE INDEX idx_tasks_wf ON tasks(workflow_id);
CREATE INDEX idx_exec_started ON executions(started_at_ms DESC);
CREATE INDEX idx_te_exec ON task_executions(execution_id);
CREATE INDEX idx_logs_te ON logs(task_execution_id, id);
CREATE INDEX idx_samples_te ON resource_samples(task_execution_id, ts_ms);
```
Normalisation note: `executions.workflow_name`, `task_executions.name` are deliberate history snapshots so history survives workflow edits/deletes.

## Schema v2 (M1) — migration step 2, applied automatically in one transaction on open
```sql
ALTER TABLE tasks ADD COLUMN allow_failure INTEGER NOT NULL DEFAULT 0 CHECK(allow_failure IN(0,1));
ALTER TABLE tasks ADD COLUMN retries_inherit INTEGER NOT NULL DEFAULT 0 CHECK(retries_inherit IN(0,1));
UPDATE tasks SET retries_inherit=1 WHERE retries=0;
ALTER TABLE task_executions ADD COLUMN skip_reason TEXT CHECK(skip_reason IS NULL OR skip_reason IN('DEPENDENCY_FAILED','PRUNED'));
ALTER TABLE task_executions ADD COLUMN allow_failure INTEGER NOT NULL DEFAULT 0 CHECK(allow_failure IN(0,1));
```
`PRAGMA user_version` = 2 (`FP_DB_SCHEMA_VERSION`).

* **Retries representation.** `retries_inherit = 1` means "no task-level value; use the `default_retries` setting"; the `retries` column then holds 0 and is ignored. `retries_inherit = 0` means an explicit value (`retries`, including an explicit 0 = disabled).
* **Why existing `retries = 0` rows become *inherit*.** Schema v1 stored a single integer and could not distinguish "omitted" from "explicit 0". The v1 engine also applied `default_retries` to *every* task with `retries = 0`. Treating v1 zeros as *inherit* therefore reproduces the exact v1 run-time behaviour for any `default_retries` value (checked by `test_M1_migration_zero_retries_keep_v1_runtime_behaviour_for_any_default`). The only visible difference is that a user can now explicitly choose 0 (disabled) afterwards; no existing configuration changes behaviour and nothing is rewritten on load. Loading and saving a migrated workflow keeps zeros as *inherit* and positive values unchanged.
* **Legacy policy text is not rewritten by the migration.** `workflows.failure_policy` of `RETRY_THEN_APPLY_POLICY` / `CONTINUE_INDEPENDENT_TASKS` is mapped (with a warning) when the workflow is loaded and stored in canonical form on the next save. `workflows.fallback_policy` is kept for schema compatibility and is written with the constant `SKIP_DEPENDENTS`; it is not used when reading canonical rows.
* **History.** Existing `task_executions` rows get `skip_reason = NULL` and `allow_failure = 0`. `task_executions.allow_failure` is a snapshot of the task's setting at run time so the summary stays correct after later edits. `GET_EXECUTION_STATUS` computes its `summary` with SQL over these columns (`failed_fatal` = `FAILED`/`TIMED_OUT` with `allow_failure = 0`).
* Migration tests: `test_db` (`test_M1_migration_*`, using the frozen v1 schema in `tests/integration/db_v1_schema.h`).

## Schema v3 (M3) — per-attempt resource usage
`execution_attempts` gains nullable `cpu_user_ms`, `cpu_sys_ms`, `max_rss_kb`, filled from the `struct rusage` returned by `wait4()` when the engine reaps the child. NULL means "not measured" (e.g. the engine died first); the value is never invented. Surfaced in `GET_EXECUTION_STATUS.attempts[]`.

## Schema v4 (F-35) — per-task resource limits
`tasks` gains `rlimit_cpu_s`, `rlimit_as_bytes`, `rlimit_nofile` (INTEGER NOT NULL DEFAULT 0, CHECK >= 0; 0 = unchanged). Applied with `setrlimit()` in the child between `fork` and `exec`; they limit that process only and are not a sandbox. Migrations v1→v4 run in order inside transactions; a database created by any earlier build upgrades in place.

## Storage policy
* Per-task output limit (`output_limit_bytes`): once exceeded, further lines are dropped and a single `system` line "output truncated" is stored.
* Resource samples are stored at most once per `sample_interval_ms`; max 2000 per task execution (oldest kept, newer dropped with downsampling every 2nd sample after that is not implemented — documented limitation: sampling stops being stored beyond the cap).
* `output_limit_execution_bytes` (default 32 MiB): same truncation behaviour across all tasks of one execution; the child is never blocked (output keeps being read and discarded).
* `retention_days` > 0 deletes executions older than N days on engine startup.
* `retention_max_executions` (default 1000) keeps the newest N *finished* executions (`fp_db_prune_count`); runs after every execution and at startup. RUNNING executions are never pruned.
* Crash recovery (OI-3): at startup `RUNNING` executions become `INTERRUPTED`, their unfinished tasks `CANCELLED`. The engine never kills PIDs read from the database.
* `log_max_total_bytes` (default 256 MiB, 0 = unlimited): after each execution the oldest *finished* executions are deleted until the stored log text fits (`fp_db_prune_log_bytes`); RUNNING ones are never deleted.
* **Space is really returned (OI-4):** the database uses `PRAGMA auto_vacuum=INCREMENTAL` (set when the file is created; an older file is converted once at open with `VACUUM`, data preserved). After any prune that deleted rows the engine runs `PRAGMA incremental_vacuum` and a truncating WAL checkpoint (`fp_db_reclaim_space`), so the file shrinks (`test_N7_pruning_returns_disk_space_to_the_filesystem`).
* **Hard ceiling (OI-4):** setting `db_max_file_bytes` (default 1 GiB, 0 = unlimited; read at engine start) becomes `PRAGMA max_page_count = bytes / page_size` (`fp_db_set_max_bytes`). Beyond it inserts fail with `SQLITE_FULL`; the engine drops the line, prints one warning on stderr, stays up, and pruning + reclaim frees room again (`test_N7_page_ceiling_*`). Output keeps being drained from children so they never block.
* Per-attempt output limit: the per-task counters restart with every attempt, so `output_limit_bytes` is effectively per attempt.
* **Not implemented — storing log lines as BLOB chunks** (Phase 01 DATABASE_DESIGN section 4.2, `log.chunk_bytes`). Reason: it would replace the per-line `logs` rows that the GUI log search/filter/export and `GET_TASK_LOGS` are built on, a design change. It also depends on the open persistence question Q-18 (SQLite versus an append-only log). Lines are stored as sanitised UTF-8 text; raw non-UTF-8 bytes are replaced in the stored copy.
* All multi-row updates (workflow + tasks + dependencies; execution + task rows) use transactions.
* Crash recovery: see the OI-3 bullet above (`INTERRUPTED` / `CANCELLED`).
