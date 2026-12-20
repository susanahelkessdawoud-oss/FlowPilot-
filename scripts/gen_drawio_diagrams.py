#!/usr/bin/env python3
"""Generates editable Draw.io (.drawio) diagrams for all 13 FlowPilot views."""
import os
import xml.sax.saxutils as sax

OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs", "diagrams")
os.makedirs(OUT_DIR, exist_ok=True)


def write_drawio(filename, title, boxes, edges):
    cells = [
        '<mxCell id="0"/>',
        '<mxCell id="1" parent="0"/>',
        f'<mxCell id="title" value="{sax.escape(title)}" style="text;html=1;fontSize=18;fontStyle=1;fontColor=#0F172A;" vertex="1" parent="1"><mxGeometry x="30" y="15" width="760" height="32" as="geometry"/></mxCell>',
    ]
    for bid, label, x, y, w, h, fill, stroke in boxes:
        esc = sax.escape(label).replace("\n", "&#xa;")
        style = f"rounded=1;whiteSpace=wrap;html=1;fillColor={fill};strokeColor={stroke};fontColor=#0F172A;fontSize=12;fontStyle=1;"
        cells.append(
            f'<mxCell id="{bid}" value="{esc}" style="{style}" vertex="1" parent="1">'
            f'<mxGeometry x="{x}" y="{y}" width="{w}" height="{h}" as="geometry"/></mxCell>'
        )
    for idx, (src, dst, lbl) in enumerate(edges, start=1):
        esc = sax.escape(lbl)
        style = "edgeStyle=orthogonalEdgeStyle;rounded=1;orthogonalLoop=1;jettySize=auto;html=1;strokeColor=#334155;strokeWidth=2;fontSize=11;"
        cells.append(
            f'<mxCell id="e{idx}" value="{esc}" style="{style}" edge="1" parent="1" source="{src}" target="{dst}">'
            f'<mxGeometry relative="1" as="geometry"/></mxCell>'
        )
    xml = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<mxfile host="app.diagrams.net" type="device">\n'
        f'  <diagram id="d1" name="{sax.escape(title)}">\n'
        '    <mxGraphModel dx="1100" dy="750" grid="1" gridSize="10" guides="1" tooltips="1" connect="1" arrows="1" fold="1" page="1" pageScale="1" pageWidth="1100" pageHeight="750">\n'
        "      <root>\n        "
        + "\n        ".join(cells)
        + "\n      </root>\n    </mxGraphModel>\n  </diagram>\n</mxfile>\n"
    )
    with open(os.path.join(OUT_DIR, filename), "w", encoding="utf-8") as f:
        f.write(xml)


# 1. System Architecture
write_drawio(
    "01_system_architecture.drawio",
    "FlowPilot — System Architecture",
    [
        ("gui", "GTK4 Desktop GUI\n(app/gui — 10 Screens)", 50, 110, 210, 75, "#DBEAFE", "#2563EB"),
        ("ctl", "flowpilotctl CLI\n(tools/flowpilotctl.c)", 50, 240, 210, 65, "#E0E7FF", "#4F46E5"),
        ("uds", "Unix Domain Socket IPC\nLength-Framed JSON v1 (0600)", 320, 165, 220, 75, "#FEF3C7", "#D97706"),
        ("eng", "FlowPilot Engine Daemon\nSingle-Threaded poll() Loop\n(IPC + Scheduler + signalfd)", 600, 150, 250, 105, "#DCFCE7", "#16A34A"),
        ("proc", "Child OS Process Groups\nfork + setpgid + execvpe + pipes", 500, 340, 220, 75, "#FCE7F3", "#DB2777"),
        ("procfs", "Linux /proc/<pid>/stat\nCPU% & RSS/VSZ Telemetry", 760, 340, 210, 75, "#F3E8FF", "#9333EA"),
        ("db", "SQLite3 Database (WAL)\nWorkflows, History, Logs, Samples", 890, 160, 210, 85, "#F1F5F9", "#475569"),
        ("p71", "fp-run CLI (Project 71)\nDirect Command Runner", 50, 350, 210, 65, "#DCFCE7", "#15803D"),
    ],
    [
        ("gui", "uds", "Non-blocking GIO"),
        ("ctl", "uds", "Framed Requests"),
        ("uds", "eng", "SO_PEERCRED"),
        ("eng", "proc", "fork/exec/kill(-pgid)"),
        ("eng", "procfs", "Sample Ticks/RSS"),
        ("eng", "db", "Prepared Tx"),
        ("p71", "proc", "fp_run_command"),
    ],
)

# 2. Use Case Diagram
write_drawio(
    "02_use_case.drawio",
    "FlowPilot — User Use Cases",
    [
        ("user", "Developer / Student\n(Desktop or CLI User)", 60, 220, 170, 80, "#DBEAFE", "#2563EB"),
        ("uc1", "Design Workflow & DAG\n(Visual Nodes & Edges)", 340, 70, 230, 55, "#F8FAFC", "#475569"),
        ("uc2", "Validate Topological Order\n& Critical Path", 340, 145, 230, 55, "#F8FAFC", "#475569"),
        ("uc3", "Execute Workflow\n(Parallel / Priority / Policies)", 340, 220, 230, 55, "#DCFCE7", "#16A34A"),
        ("uc4", "Monitor Live /proc CPU & RSS\nand Separate stdout/stderr Logs", 340, 295, 240, 60, "#FEF3C7", "#D97706"),
        ("uc5", "Cancel Process Groups\n(SIGTERM -> Grace -> SIGKILL)", 340, 375, 240, 55, "#FEE2E2", "#DC2626"),
        ("uc6", "Inspect Persisted SQLite\nHistory & Export Logs", 340, 450, 230, 55, "#F3E8FF", "#9333EA"),
    ],
    [("user", f"uc{i}", "") for i in range(1, 7)],
)

# 3. Activity Diagram
write_drawio(
    "03_activity_workflow_execution.drawio",
    "FlowPilot — Workflow Execution Activity",
    [
        ("s1", "Receive RUN_WORKFLOW", 80, 80, 190, 50, "#DBEAFE", "#2563EB"),
        ("s2", "Validate Schema & Kahn DAG\n(Reject Cycles / Missing Deps)", 80, 165, 220, 60, "#FEF3C7", "#D97706"),
        ("s3", "Begin SQLite Transaction:\nCreate Execution & PENDING Tasks", 80, 260, 230, 60, "#F1F5F9", "#475569"),
        ("s4", "Push In-Degree 0 Tasks\nto Max-Heap Priority Queue", 380, 165, 220, 60, "#DCFCE7", "#16A34A"),
        ("s5", "Pop Highest-Priority Task\nwhile running < max_concurrency", 380, 260, 230, 60, "#DCFCE7", "#16A34A"),
        ("s6", "fp_spawn(): pipe2 + fork +\nsetpgid + dup2 + execvpe", 380, 360, 230, 65, "#FCE7F3", "#DB2777"),
        ("s7", "poll() Loop: Drain Pipes,\nSample /proc, Check Deadlines", 680, 260, 230, 65, "#E0E7FF", "#4F46E5"),
        ("s8", "waitpid() Reap -> Apply Retry\nor Failure Policy -> Release Deps", 680, 360, 240, 65, "#FEF3C7", "#D97706"),
        ("s9", "All Tasks Terminal -> Persist\nFinal Status & Broadcast Event", 680, 465, 240, 60, "#DCFCE7", "#15803D"),
    ],
    [
        ("s1", "s2", ""),
        ("s2", "s3", "valid"),
        ("s3", "s4", ""),
        ("s4", "s5", ""),
        ("s5", "s6", "slot free"),
        ("s6", "s7", "CLOEXEC ok"),
        ("s7", "s8", "SIGCHLD"),
        ("s8", "s5", "more ready"),
        ("s8", "s9", "n_terminal == n"),
    ],
)

# 4. Sequence Diagram (represented cleanly as ordered interaction flow)
write_drawio(
    "04_sequence_run_workflow.drawio",
    "FlowPilot — Sequence: GUI -> Engine -> Scheduler -> OS Child -> SQLite",
    [
        ("g", "1. GTK4 GUI\nSends RUN_WORKFLOW", 40, 90, 175, 65, "#DBEAFE", "#2563EB"),
        ("e1", "2. Engine IPC\nLoads Workflow & Validates DAG", 250, 90, 200, 65, "#FEF3C7", "#D97706"),
        ("d1", "3. SQLite DB\nInserts execution + task rows", 485, 90, 195, 65, "#F1F5F9", "#475569"),
        ("sc", "4. Scheduler\nfp_sched_next_to_start()", 715, 90, 190, 65, "#DCFCE7", "#16A34A"),
        ("os", "5. POSIX Kernel\nfork + setpgid + execvpe", 715, 215, 190, 65, "#FCE7F3", "#DB2777"),
        ("pl", "6. Engine poll()\nReads stdout/stderr & /proc", 485, 215, 195, 65, "#E0E7FF", "#4F46E5"),
        ("ev", "7. Broadcast EVENT\ntask_state & task_log -> GUI", 250, 215, 200, 65, "#DBEAFE", "#2563EB"),
        ("fn", "8. SIGCHLD + waitpid()\nFinalize DB & execution_finished", 40, 215, 185, 65, "#DCFCE7", "#15803D"),
    ],
    [("g", "e1", "UDS JSON"), ("e1", "d1", "BEGIN/COMMIT"), ("d1", "sc", ""), ("sc", "os", "fp_spawn"), ("os", "pl", "pipes"), ("pl", "ev", "frame"), ("ev", "fn", "reap")],
)

# 5. Component Diagram
write_drawio(
    "05_component_diagram.drawio",
    "FlowPilot — Modular C17 Library & Executable Components",
    [
        ("util", "shared/utilities\nutil.c, version.c", 60, 90, 180, 60, "#F1F5F9", "#475569"),
        ("mod", "shared/models\nmodel.c, hashtable.c, taskstate.c", 60, 185, 220, 65, "#DBEAFE", "#2563EB"),
        ("proto", "shared/protocol\nprotocol.c, client.c", 60, 285, 200, 60, "#FEF3C7", "#D97706"),
        ("core", "engine/core\ngraph.c (Kahn/DP), queue.c (Heap)", 340, 90, 230, 65, "#DCFCE7", "#16A34A"),
        ("sched", "engine/scheduler\nscheduler.c (Policies & Retries)", 340, 185, 230, 65, "#DCFCE7", "#16A34A"),
        ("proc", "engine/process\nspawn.c, runner.c", 340, 285, 210, 60, "#FCE7F3", "#DB2777"),
        ("mon", "engine/monitoring\nprocmon.c (/proc parser)", 340, 375, 210, 60, "#F3E8FF", "#9333EA"),
        ("db", "engine/database\ndb.c (SQLite3 + Migrations)", 630, 185, 215, 65, "#F1F5F9", "#475569"),
        ("ipc", "engine/ipc\nserver.c (UDS poll)", 630, 285, 200, 60, "#FEF3C7", "#D97706"),
        ("bins", "Executables:\nflowpilot-engine | flowpilot-gui\nflowpilotctl | fp-run", 630, 375, 240, 80, "#E0E7FF", "#4F46E5"),
    ],
    [("mod", "util", ""), ("core", "mod", ""), ("sched", "core", ""), ("sched", "proc", ""), ("db", "mod", ""), ("ipc", "proto", ""), ("bins", "ipc", ""), ("bins", "sched", ""), ("bins", "db", ""), ("bins", "mon", "")],
)

# 6. Deployment Diagram
write_drawio(
    "06_deployment_diagram.drawio",
    "FlowPilot — Linux / Ubuntu WSL2 Runtime Deployment",
    [
        ("host", "Ubuntu Linux / WSL2 Host (POSIX Kernel + /proc + WSLg Wayland/X11)", 40, 60, 940, 40, "#E2E8F0", "#334155"),
        ("guip", "Process: flowpilot-gui\n(GTK4 + Cairo UI, No fork of tasks)", 60, 140, 240, 80, "#DBEAFE", "#2563EB"),
        ("sock", "$XDG_RUNTIME_DIR/flowpilot/engine.sock\n(AF_UNIX, 0600, SO_PEERCRED)", 350, 145, 260, 70, "#FEF3C7", "#D97706"),
        ("engp", "Process: flowpilot-engine\n(Single-Threaded poll + signalfd)", 660, 140, 260, 80, "#DCFCE7", "#16A34A"),
        ("sqlf", "~/.local/share/flowpilot/flowpilot.db\n(SQLite3 WAL + SHM files)", 660, 280, 260, 70, "#F1F5F9", "#475569"),
        ("chp", "Task Process Groups (pgid == leader pid)\nChild 1..N with nonblocking pipes", 350, 280, 260, 75, "#FCE7F3", "#DB2777"),
    ],
    [("guip", "sock", "IPC v1"), ("sock", "engp", "accept4"), ("engp", "sqlf", "SQLite3"), ("engp", "chp", "fork/exec/waitpid")],
)

# 7. Workflow DAG
write_drawio(
    "07_workflow_dag.drawio",
    "FlowPilot — Example Diamond Workflow DAG & Critical Path",
    [
        ("n1", "kernel_info\n(/bin/uname -a)\nin-deg=0 | est=50ms", 60, 180, 190, 75, "#DCFCE7", "#16A34A"),
        ("n2", "branch_cpu\n(grep /proc/cpuinfo)\nin-deg=1 | est=200ms", 330, 90, 200, 75, "#DCFCE7", "#16A34A"),
        ("n3", "branch_mem\n(head /proc/meminfo)\nin-deg=1 | est=200ms", 330, 270, 200, 75, "#DBEAFE", "#2563EB"),
        ("n4", "final_report\n(/bin/echo summary)\nin-deg=2 | est=50ms", 620, 180, 195, 75, "#DCFCE7", "#16A34A"),
    ],
    [("n1", "n2", "critical (50ms)"), ("n1", "n3", "dep"), ("n2", "n4", "critical (250ms)"), ("n3", "n4", "join")],
)

# 8. Task State Machine
write_drawio(
    "08_task_state_machine.drawio",
    "FlowPilot — 10-State Validated Task State Machine",
    [
        ("pe", "PENDING", 50, 180, 120, 45, "#F1F5F9", "#475569"),
        ("re", "READY", 220, 180, 120, 45, "#FEF3C7", "#D97706"),
        ("st", "STARTING", 390, 180, 120, 45, "#DBEAFE", "#2563EB"),
        ("ru", "RUNNING", 560, 180, 120, 45, "#93C5FD", "#1D4ED8"),
        ("rw", "RETRY_WAIT", 390, 310, 130, 45, "#FDE68A", "#B45309"),
        ("su", "SUCCEEDED", 770, 80, 130, 45, "#DCFCE7", "#16A34A"),
        ("fa", "FAILED", 770, 155, 130, 45, "#FEE2E2", "#DC2626"),
        ("to", "TIMED_OUT", 770, 235, 130, 45, "#FECACA", "#B91C1C"),
        ("ca", "CANCELLED", 220, 310, 130, 45, "#E2E8F0", "#64748B"),
        ("sk", "SKIPPED", 50, 310, 120, 45, "#E2E8F0", "#64748B"),
    ],
    [
        ("pe", "re", "deps=0"),
        ("pe", "sk", "dep failed"),
        ("pe", "ca", "cancel"),
        ("re", "st", "slot free"),
        ("re", "ca", "cancel"),
        ("st", "ru", "exec ok"),
        ("st", "fa", "exec err"),
        ("st", "rw", "retry"),
        ("ru", "su", "exit 0"),
        ("ru", "fa", "exit!=0/sig"),
        ("ru", "to", "deadline"),
        ("ru", "rw", "retry"),
        ("ru", "ca", "killed"),
        ("rw", "re", "delay due"),
    ],
)

# 9. Process Lifecycle
write_drawio(
    "09_process_lifecycle.drawio",
    "FlowPilot — POSIX Child Process Creation, Supervision & Reaping Lifecycle",
    [
        ("p1", "Parent: pipe2(stdout, stderr, errp O_CLOEXEC)", 60, 80, 290, 55, "#DBEAFE", "#2563EB"),
        ("p2", "fork() -> Child PID", 60, 165, 290, 50, "#DBEAFE", "#2563EB"),
        ("c1", "Child: setpgid(0,0) + reset sigmask/SIGPIPE\n+ dup2(/dev/null, pipes) + chdir + setrlimit", 420, 80, 300, 70, "#FCE7F3", "#DB2777"),
        ("c2", "Child: execvpe(exe, argv, envp)\nOn error: write(errp,{stage,errno}); _exit(127)", 420, 185, 300, 65, "#FEE2E2", "#DC2626"),
        ("p3", "Parent: read(errp) -> EOF means exec succeeded\nSet out_fd/err_fd O_NONBLOCK -> poll()", 60, 265, 300, 65, "#DCFCE7", "#16A34A"),
        ("p4", "Timeout / Cancel:\nkill(-pgid, SIGTERM) -> grace -> kill(-pgid, SIGKILL)", 420, 285, 310, 60, "#FEF3C7", "#D97706"),
        ("p5", "waitpid(pid, &ws, WNOHANG) + drain final pipe EOF\n+ final kill(-pgid, SIGKILL) orphan sweep", 230, 385, 340, 65, "#DCFCE7", "#15803D"),
    ],
    [("p1", "p2", ""), ("p2", "c1", "pid==0"), ("c1", "c2", ""), ("c2", "p3", "CLOEXEC EOF"), ("p3", "p4", "deadline"), ("p3", "p5", "SIGCHLD"), ("p4", "p5", "reap")],
)

# 10. IPC Communication
write_drawio(
    "10_ipc_communication.drawio",
    "FlowPilot — Length-Framed Unix Domain Socket IPC Protocol v1",
    [
        ("fr", "Wire Frame: [uint32 Big-Endian Length (1..1048576)] + [UTF-8 JSON Envelope]", 140, 75, 620, 50, "#FEF3C7", "#D97706"),
        ("rq", "Client Request Envelope\n{protocol_version:1, request_id:N,\nmessage_type:'RUN_WORKFLOW', payload:{...}}", 80, 175, 270, 80, "#DBEAFE", "#2563EB"),
        ("sv", "Engine IPC Server (engine/ipc/server.c)\nfp_frame_reader + SO_PEERCRED UID check\n+ 16 MiB outbuf cap", 400, 175, 280, 80, "#DCFCE7", "#16A34A"),
        ("rs", "Matched Response Envelope\n{protocol_version:1, request_id:N,\nmessage_type:'RESPONSE', payload:{ok:true,data:{...}}}", 80, 310, 290, 80, "#F1F5F9", "#475569"),
        ("ev", "Asynchronous Broadcast Event\n{protocol_version:1, request_id:0,\nmessage_type:'EVENT', payload:{event:'task_log',...}}", 430, 310, 290, 80, "#F3E8FF", "#9333EA"),
    ],
    [("rq", "sv", "partial-safe read"), ("sv", "rs", "MSG_NOSIGNAL"), ("sv", "ev", "all clients")],
)

# 11. Database ER Diagram
write_drawio(
    "11_database_er_diagram.drawio",
    "FlowPilot — Normalized SQLite3 Entity-Relationship Diagram (Schema v4)",
    [
        ("wf", "workflows\nPK id\nname, description\nfailure_policy (3 canonical)\nmax_concurrency, updated_at_ms\n(fallback_policy: legacy column)", 40, 80, 215, 115, "#DBEAFE", "#2563EB"),
        ("tk", "tasks\nPK id | FK workflow_id\ntask_key, name, executable\nargs_json, cwd, env_json\npriority, timeout_ms, retries\nretries_inherit, allow_failure (v2)\nrlimit_cpu_s/as_bytes/nofile (v4)", 315, 65, 220, 160, "#E0E7FF", "#4F46E5"),
        ("dp", "dependencies\nPK (workflow_id, task_key, depends_on_key)\nFK workflow_id", 315, 220, 250, 75, "#E0E7FF", "#4F46E5"),
        ("ex", "executions\nPK id | FK workflow_id (SET NULL)\nworkflow_name, status\nstarted_at_ms, duration_ms", 40, 250, 225, 105, "#DCFCE7", "#16A34A"),
        ("te", "task_executions\nPK id | FK execution_id\ntask_key, state, attempts\nexit_code, term_signal, error\nskip_reason, allow_failure (v2)", 315, 330, 225, 120, "#DCFCE7", "#16A34A"),
        ("at", "execution_attempts\nPK id | FK task_execution_id\nattempt_no, pid, outcome\ncpu_user_ms, cpu_sys_ms\nmax_rss_kb (v3, wait4)", 615, 230, 220, 115, "#FEF3C7", "#D97706"),
        ("lg", "logs\nPK id | FK task_execution_id\nattempt_no, ts_ms, stream, line", 615, 340, 220, 85, "#F1F5F9", "#475569"),
        ("sm", "resource_samples\nPK id | FK task_execution_id\nts_ms, pid, cpu_percent, rss_kb", 615, 450, 220, 85, "#F3E8FF", "#9333EA"),
        ("st", "settings\nPK key\nvalue", 40, 405, 180, 65, "#F8FAFC", "#475569"),
    ],
    [
        ("wf", "tk", "1:N CASCADE"),
        ("wf", "dp", "1:N CASCADE"),
        ("wf", "ex", "1:N SET NULL"),
        ("ex", "te", "1:N CASCADE"),
        ("te", "at", "1:N CASCADE"),
        ("te", "lg", "1:N CASCADE"),
        ("te", "sm", "1:N CASCADE"),
    ],
)

# 12. Object diagram (UML): one concrete mid-run snapshot of the example diamond workflow
write_drawio(
    "12_object_diagram.drawio",
    "FlowPilot — Object Diagram: runtime snapshot of 'Linux System Inspection' mid-run (examples/demo_pipeline.json)",
    [
        ("o_wf", "wf : fp_workflow\nname = 'Linux System Inspection & Build Verification'\nmax_concurrency = 3\nfailure_policy = SKIP_DEPENDENTS\nn_tasks = 4", 40, 70, 330, 100, "#DBEAFE", "#2563EB"),
        ("o_t1", "kernel_info : fp_task\n/bin/uname -a\ndeps = []", 40, 220, 190, 75, "#E0E7FF", "#4F46E5"),
        ("o_t2", "branch_cpu : fp_task\n/bin/sh -c ...\ndeps = [kernel_info]", 260, 220, 190, 75, "#E0E7FF", "#4F46E5"),
        ("o_t3", "branch_mem : fp_task\n/bin/sh -c ...\ndeps = [kernel_info]", 480, 220, 190, 75, "#E0E7FF", "#4F46E5"),
        ("o_t4", "final_report : fp_task\n/bin/echo\ndeps = [branch_cpu, branch_mem]", 700, 220, 220, 75, "#E0E7FF", "#4F46E5"),
        ("o_sch", "sched : fp_sched\n4 task slots (fp_task_rt)\nkernel_info = SUCCEEDED\nbranch_cpu = RUNNING, branch_mem = RUNNING\nfinal_report = PENDING (in-degree 2)\nrunning_count = 2 <= max_concurrency 3", 40, 350, 330, 125, "#DCFCE7", "#16A34A"),
        ("o_ex", "ex : active_exec (engine.c)\nexec_id = 1  (database row id)\nwf -> workflow above\nsched -> sched above\ntasks[] = 4 x active_task", 430, 350, 270, 105, "#DCFCE7", "#16A34A"),
        ("o_at", "tasks[1], tasks[2] : active_task\npid = <kernel-assigned at fork>\nstdout/stderr pipe fds (O_NONBLOCK)\nline buffers + out_bytes/err_bytes\nte_id -> task_executions row", 740, 350, 250, 125, "#FEF3C7", "#D97706"),
        ("o_cl", "c : fp_ipc_client\nGUI connection (UID checked)\nsubscription: topics {state, logs, metrics}", 40, 520, 330, 75, "#F3E8FF", "#9333EA"),
        ("o_db", "db : fp_db (SQLite file, schema v4)\nexecutions #1 = RUNNING\ntask_executions x4, logs, resource_samples", 430, 520, 300, 85, "#F1F5F9", "#475569"),
    ],
    [
        ("o_wf", "o_t1", "tasks[0]"), ("o_wf", "o_t2", "tasks[1]"), ("o_wf", "o_t3", "tasks[2]"), ("o_wf", "o_t4", "tasks[3]"),
        ("o_ex", "o_sch", "sched"), ("o_ex", "o_wf", "wf"), ("o_ex", "o_at", "tasks[]"),
        ("o_cl", "o_ex", "receives task_state/task_log events"), ("o_ex", "o_db", "te_id / exec_id rows"),
    ],
)

# 13. Communication diagram (UML): numbered messages for RUN_WORKFLOW (function names from the source)
write_drawio(
    "13_communication_diagram.drawio",
    "FlowPilot — Communication Diagram: RUN_WORKFLOW (numbered message order, source function names)",
    [
        ("c_gui", "GUI connection\napp/gui/gui_ipc.c\nfp_gui_conn_call()", 40, 80, 200, 80, "#DBEAFE", "#2563EB"),
        ("c_ipc", "IPC server\nengine/ipc/server.c\nframe reader, UID check,\nsubscription filter", 360, 80, 220, 90, "#FEF3C7", "#D97706"),
        ("c_eng", "Engine core\nengine/engine.c\nhandle_run_workflow() / launch_execution()\npoll loop: reap_children()", 360, 260, 260, 100, "#DCFCE7", "#16A34A"),
        ("c_sch", "Scheduler\nengine/scheduler/scheduler.c\nfp_sched_new() / fp_sched_next_to_start()\nfp_sched_finished()", 40, 260, 250, 100, "#E0E7FF", "#4F46E5"),
        ("c_spw", "Process layer\nengine/process/spawn.c\nfp_spawn(): pipe2 + fork + execvpe\nchild: setpgid, dup2, exec", 700, 260, 260, 100, "#F3E8FF", "#9333EA"),
        ("c_db", "Database\nengine/database/db.c\nfp_db_exec_create(), fp_db_log_insert(),\nfp_db_te_update()", 360, 450, 260, 90, "#F1F5F9", "#475569"),
    ],
    [
        ("c_gui", "c_ipc", "1: RUN_WORKFLOW {workflow_id}"),
        ("c_ipc", "c_eng", "2: dispatch by message_type"),
        ("c_eng", "c_sch", "3: fp_sched_new(wf); 6: next_to_start"),
        ("c_eng", "c_db", "4: exec_create; 9: log_insert; 12: te_update"),
        ("c_eng", "c_spw", "7: fp_spawn(argv, no shell)"),
        ("c_spw", "c_eng", "8: stdout/stderr lines (poll POLLIN)"),
        ("c_eng", "c_ipc", "5: reply {execution_id}; 10: task_log; 13: execution_finished"),
        ("c_ipc", "c_gui", "11: events to subscribers"),
        ("c_spw", "c_eng", "12: wait4() exit status + rusage"),
    ],
)

print("Generated 13 Draw.io files in", OUT_DIR)
