# TA_APPROVAL_QUESTIONS (Phase 00, DRAFT)

## A. Questions for the TA
1. Is the official Project 71 scope exactly "fork, exec, wait", and may we extend it into a larger workflow manager? Will extra scope be graded or risk penalty?
2. Is a GTK4 GUI allowed/expected, or must the project be a CLI program?
3. Is WSL2 Ubuntu acceptable for development and demonstration, or must it run on native Ubuntu?
4. Which languages/standards are required (C17 vs C99/C11)? Any forbidden libraries?
5. Are external libraries (GTK4, GLib, JSON-GLib, SQLite3, Check) permitted? Is a database acceptable?
6. Is a separate Engine process with Unix-domain-socket IPC acceptable, or must everything be one program?
7. What are the deliverables (report format, presentation length, viva, demo) and the grading rubric?
8. Team size, and are individual contribution evidence/GitHub history required?
9. Must the repository be on a specific platform/classroom, and are there submission deadlines per milestone?
10. Is Draw.io acceptable for diagrams, or is UML tooling mandated?

## B. Decisions needed from the user (not the TA)
| # | Decision | Recommendation |
|---|----------|----------------|
| D1 | Provide the official Systems Programming Project Catalog (and any rubric). | Required before Phase 01. |
| D2 | Repo location: use `C:\Users\user\Desktop\Sys proj\flowpilot` (created now, was empty). | Approve, or name another path. |
| D3 | Dev environment: install WSL2 + Ubuntu and build there. | Approve (needs admin + reboot). |
| D4 | Team size, member names, skills, GitHub usernames. | Needed for responsibility matrix (Phase 02/15). |
| D5 | JSON library choice for Engine (JSON-GLib vs lighter C lib). | Decide in Phase 01. |
| D6 | Cut order if time runs short. | Bonuses first (F-17, F-25, F-24). |
