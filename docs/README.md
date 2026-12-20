# FlowPilot documentation

This is the index of everything in `docs/`. For a first overview, read the [project README](../README.md).

## Architecture and design

| Document | What it covers |
|---|---|
| [ARCHITECTURE.md](architecture/ARCHITECTURE.md) | Components, modules, dependency rule, data flow, failure policies, task state machine |
| [IPC_PROTOCOL.md](architecture/IPC_PROTOCOL.md) | Unix-socket protocol v1: framing, envelope, every request, event and error code |
| [SYSTEM_CALLS_AND_MONITORING.md](architecture/SYSTEM_CALLS_AND_MONITORING.md) | POSIX system calls used by the process layer and `/proc` monitoring |
| [DESIGN_PATTERNS.md](architecture/DESIGN_PATTERNS.md) | Design patterns used in the engine and GUI |
| [ALGORITHMS_AND_DATA_STRUCTURES.md](algorithms/ALGORITHMS_AND_DATA_STRUCTURES.md) | DAG, Kahn's topological sort, critical path, queues and heap, hash table, state machine |
| [SCHEMA.md](database/SCHEMA.md) | SQLite schema (v1 to v4) and migrations |
| [SECURITY_AND_LIMITATIONS.md](security/SECURITY_AND_LIMITATIONS.md) | Threat model, implemented protections, non-goals |
| [GUI design system](../design-system/flowpilot/MASTER.md) | Colour tokens, typography, components and states of the GTK4 interface |

## Diagrams

Thirteen editable [draw.io](https://www.drawio.com/) diagrams in [`diagrams/`](diagrams). Open them in draw.io or
diagrams.net; they can be regenerated with `python3 scripts/gen_drawio_diagrams.py`.

| # | Diagram | # | Diagram |
|---|---|---|---|
| 01 | [System architecture](diagrams/01_system_architecture.drawio) | 08 | [Task state machine](diagrams/08_task_state_machine.drawio) |
| 02 | [Use cases](diagrams/02_use_case.drawio) | 09 | [Process lifecycle](diagrams/09_process_lifecycle.drawio) |
| 03 | [Activity: workflow execution](diagrams/03_activity_workflow_execution.drawio) | 10 | [IPC communication](diagrams/10_ipc_communication.drawio) |
| 04 | [Sequence: run a workflow](diagrams/04_sequence_run_workflow.drawio) | 11 | [Database ER diagram](diagrams/11_database_er_diagram.drawio) |
| 05 | [Components](diagrams/05_component_diagram.drawio) | 12 | [Object diagram](diagrams/12_object_diagram.drawio) |
| 06 | [Deployment](diagrams/06_deployment_diagram.drawio) | 13 | [Communication diagram](diagrams/13_communication_diagram.drawio) |
| 07 | [Workflow DAG](diagrams/07_workflow_dag.drawio) | | |

## Screenshots

Real captures of the GTK4 application from a live engine, in [`screenshots/gui/`](screenshots/gui):

| Folder | Contents |
|---|---|
| [`gui/`](screenshots/gui) | The 10 screens (dark theme) and Designer runs that succeeded and failed |
| [`gui/light/`](screenshots/gui/light) | The 10 screens in the light theme |
| [`gui/sizes/`](screenshots/gui/sizes) | Every screen at 1024×768, 1280×800 and 1520×920, in both themes |
| [`gui/states/`](screenshots/gui/states) | Designer canvas with live task states, logs and metrics |
| [`gui/dialogs/`](screenshots/gui/dialogs) | Confirmation dialogs and their results |
| [`gui/empty/`](screenshots/gui/empty) | Empty states of each screen |
| [`gui/errors/`](screenshots/gui/errors) | Input validation errors |
| [`gui/keyboard/`](screenshots/gui/keyboard) | Keyboard focus and keyboard editing of the Designer canvas |
| [`gui/settings/`](screenshots/gui/settings) | The Settings screen, top and bottom |

## Testing and verification

| Document | What it covers |
|---|---|
| [TESTING_AND_BENCHMARKS.md](testing/TESTING_AND_BENCHMARKS.md) | Test suites, Valgrind, sanitizers and the concurrency benchmark |
| [Final audit report](Final_Audit/FINAL_AUDIT_REPORT.md) ([PDF](Final_Audit/FlowPilot_Final_Audit_Report.pdf)) | Final verification of the submission against the course requirements |
| [Final audit evidence](Final_Audit/evidence) | Raw output: builds, CTest runs, Check test counts, Valgrind, command-runner probes, feature runs, fresh screenshots |

## Requirements and planning

| Document | What it covers |
|---|---|
| [REQUIREMENTS.md](phase00/REQUIREMENTS.md) | Functional and non-functional requirements, assumptions |
| [FEATURE_MATRIX.md](phase00/FEATURE_MATRIX.md) | Features by priority |
| [ACCEPTANCE_CRITERIA.md](phase00/ACCEPTANCE_CRITERIA.md) | Acceptance criteria |
| [PHASE_PLAN.md](phase00/PHASE_PLAN.md) | Development phases |
| [RISKS.md](phase00/RISKS.md) | Risks and mitigations |
| [ENVIRONMENT_CHECK.md](phase00/ENVIRONMENT_CHECK.md) | Development environment check |
| [TA_APPROVAL_QUESTIONS.md](phase00/TA_APPROVAL_QUESTIONS.md) | Open questions for the teaching assistant |

## Reports and academic submission

| Document | What it covers |
|---|---|
| [Project report](Project_Report) (DOCX and PDF) | The full project report |
| [Academic submission](Academic_Submission) | IEEE-style conference paper and the course project sheet |

## Development records

[`audit/`](audit) holds dated records written during development: requirement and course-alignment audits,
milestone proposals and reports, the roadmap, pre-submission checklists, the GUI audit and the changelog.
They are kept as written. Where a record differs from the current source, the source and the
[final audit](Final_Audit/FINAL_AUDIT_REPORT.md) are authoritative.

Some of these records mention presentation, viva and study material that the team prepared privately. That material
is not part of this repository.

## Team

| Document | What it covers |
|---|---|
| [RESPONSIBILITY_MATRIX.md](team/RESPONSIBILITY_MATRIX.md) | Team roster and the proposed module roles |
| [TEAM_WORKFLOW.md](team/TEAM_WORKFLOW.md) | Git and GitHub collaboration workflow |
| [CONTRIBUTING.md](../CONTRIBUTING.md) | Coding rules and pull-request checklist |
