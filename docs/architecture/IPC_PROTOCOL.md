# FlowPilot IPC Protocol v1

Transport: Unix domain socket (SOCK_STREAM). Default path: `$XDG_RUNTIME_DIR/flowpilot/engine.sock`, falling back to `/tmp/flowpilot-<uid>/engine.sock`. Override with `--socket PATH` / `FLOWPILOT_SOCKET`.

## Framing
`[uint32 big-endian length N][N bytes UTF-8 JSON]`. `N` must be 1…1 048 576 (1 MiB). Larger ⇒ engine replies `MESSAGE_TOO_LARGE` (if it can) and closes the connection. Partial reads/writes are handled on both sides by `fp_frame_reader` / `fp_outbuf`.

## Envelope
```json
{"protocol_version":1,"request_id":42,"message_type":"LIST_WORKFLOWS","payload":{}}
```
Response (same `request_id`):
```json
{"protocol_version":1,"request_id":42,"message_type":"RESPONSE","payload":{"ok":true,"data":{...}}}
{"protocol_version":1,"request_id":42,"message_type":"RESPONSE","payload":{"ok":false,"error":{"code":"NOT_FOUND","message":"..."}}}
```
Events (engine → every connected client, `request_id` 0):
```json
{"protocol_version":1,"request_id":0,"message_type":"EVENT","payload":{"event":"task_state","execution_id":3,"task_key":"build","state":"RUNNING","pid":1234}}
```
`task_state` also carries `attempts`, and `skip_reason` (`DEPENDENCY_FAILED` or `PRUNED`) when `state` is `SKIPPED`. `execution_finished.summary` = `{succeeded, failed_fatal, failed_tolerated, skipped, cancelled}` (a failed `allow_failure` task counts as `failed_tolerated`, not `failed_fatal`).
```json
```
Event names: `task_state`, `task_log` (`stream`,`line`,`ts_ms`), `execution_started`, `execution_finished` (`execution_id`,`status`,`duration_ms`,`summary`), `workflows_changed`.

Error codes: `BAD_JSON`, `BAD_VERSION`, `BAD_REQUEST`, `UNKNOWN_TYPE`, `MESSAGE_TOO_LARGE`, `NOT_FOUND`, `INVALID_WORKFLOW`, `DB_ERROR`, `BUSY`, `INTERNAL`.

## Requests
| message_type | payload | data |
|---|---|---|
| PING | {} | `{"pong":true}` |
| GET_ENGINE_STATUS | {} | `{version,pid,uptime_s,db_path,running_tasks,active_executions,max_concurrent_processes}` |
| CREATE_WORKFLOW | `{workflow}` | `{id, warnings:[str]}` |
| UPDATE_WORKFLOW | `{id, workflow}` | `{id, warnings:[str]}` |
| DELETE_WORKFLOW | `{id}` | `{}` |
| DUPLICATE_WORKFLOW | `{id}` | `{id}` |
| LIST_WORKFLOWS | {} | `{workflows:[{id,name,description,task_count,updated_at_ms}]}` |
| GET_WORKFLOW | `{id}` | `{id, workflow}` (`workflow.warnings` present only when a legacy value was mapped) |
| VALIDATE_WORKFLOW | `{workflow}` | `{valid, errors:[str], warnings:[str], order:[task ids], critical_path:{ids, estimated_ms}}` |
| RUN_WORKFLOW | `{workflow_id, max_concurrency?}` | `{execution_id}` |
| CANCEL_WORKFLOW | `{execution_id}` | `{}` |
| GET_EXECUTION_STATUS | `{execution_id}` | `{execution:{...}, tasks:[{id,task_key,name,state,attempts,pid,exit_code,term_signal,started_at_ms,ended_at_ms,error,skip_reason,allow_failure}], summary:{succeeded,failed_fatal,failed_tolerated,skipped,cancelled,unfinished}, attempts:[...]}` (`skip_reason` is `null` unless the task was skipped) |
| GET_TASK_LOGS | `{execution_id, task_key?, stream?("stdout"/"stderr"), search?, after_id?, limit?}` | `{logs:[{id,task_key,stream,ts_ms,line}], truncated}` |
| GET_PROCESS_METRICS | `{execution_id}` | `{processes:[{task_key,pid,ppid,state,runtime_ms,cpu_percent,rss_kb,vsz_kb}]}` (running tasks, live sample) |
| GET_EXECUTION_HISTORY | `{limit?, offset?, workflow_id?}` | `{executions:[{id,workflow_id,workflow_name,status,started_at_ms,ended_at_ms,duration_ms}]}` |
| GET_DASHBOARD | {} | `{workflows,executions,succeeded,failed,running_tasks,recent:[...]}` |
| GET_SETTINGS / SET_SETTINGS | `{}` / `{settings:{k:v}}` | `{settings:{k:v}}` |
| GET_EXECUTION_SAMPLES | `{execution_id, task_key?}` | `{samples:[{task_key,ts_ms,cpu_percent,rss_kb}]}` |
| GET_STATS | {} | alias of GET_DASHBOARD plus `executions_total`, `interrupted` (spec name) |
| RUN_COMMAND | `{argv:[str..], cwd?, env?:{k:v}, timeout_ms?}` | `{execution_id}` — ad-hoc one-task execution (`workflow_id` NULL in history, name `command: <exe>`); no shell, `argv[0]` is exec'd directly; never retried; `BAD_REQUEST` for empty/non-string argv, bad timeout or env |
| SUBSCRIBE | `{topics?:["state"\|"logs"\|"metrics"], execution_id?}` | `{subscription_id, topics}` — filters the events this connection receives. No subscription = every event (backward compatible). `state` = `execution_started`, `task_state`, `execution_finished`; `logs` = `task_log`; `metrics` = `task_metrics` (one event per running task per sample tick: `execution_id, task_key, pid, ts_ms, cpu_percent, rss_kb, vsz_kb`, read from `/proc`; emitted only while the task is alive). Up to 8 per connection (`LIMIT_EXCEEDED`) |
| UNSUBSCRIBE | `{subscription_id}` | `{}` or `NOT_FOUND` |
| SHUTDOWN_ENGINE | {} | `{}` (cancels running executions, then exits) |

Settings keys: `max_concurrent_processes` (default 4), `default_timeout_ms` (0 = none), `default_retries`, `output_limit_bytes` (per task, default 1 048 576), `kill_grace_ms` (3000), `sample_interval_ms` (500), `theme` (`system|light|dark`), `retention_days` (0 = keep), `output_limit_execution_bytes` (per execution over all tasks, default 33 554 432, min 65 536), `retention_max_executions` (keep newest N finished executions, default 1000, 0 = off), `db_max_file_bytes` (database file ceiling via `max_page_count`, default 1 073 741 824, 0 = unlimited, applied at engine start), `log_max_total_bytes` (total stored log text; oldest finished executions are deleted first, running ones never; default 268 435 456, 0 = unlimited).

## Workflow object
```json
{"name":"Demo","description":"","failure_policy":"SKIP_DEPENDENTS",
 "max_concurrency":2,
 "tasks":[{"id":"a","name":"Say hi","executable":"/bin/echo","args":["hi"],"cwd":"","env":["K=V"],
           "priority":0,"timeout_ms":0,"retries":null,"allow_failure":false,"retry_delay_ms":0,"backoff":false,
           "estimated_ms":0,"depends_on":[],"x":40,"y":40}]}
```
`failure_policy` ∈ `STOP_WORKFLOW`, `CONTINUE_INDEPENDENT`, `SKIP_DEPENDENTS` (canonical). Deprecated input aliases: `CONTINUE_INDEPENDENT_TASKS` (= `CONTINUE_INDEPENDENT`) and `RETRY_THEN_APPLY_POLICY` (mapped to the optional input-only `fallback_policy`, default `SKIP_DEPENDENTS`); both produce a `warnings` entry. `fallback_policy` is never emitted. `retries`: absent or `null` = inherit the `default_retries` setting (serialised as `null`), `0` = explicitly no retries, `1..10` = that many retries; negative or non-numeric values are rejected. `allow_failure` must be a boolean (default `false`). See ARCHITECTURE.md section 5a for the semantics. Higher `priority` runs first among ready tasks. Task `id` is unique within the workflow (`[A-Za-z0-9_.-]{1,64}`).

## Execution status values
Execution: `RUNNING`, `SUCCEEDED`, `FAILED`, `CANCELLED`, `INTERRUPTED` (set at engine start for executions that were running when the engine died; their open tasks become `CANCELLED` with error `engine restarted`). Task: the ten states of the state machine. Skip reasons: `DEPENDENCY_FAILED`, `PRUNED`.
