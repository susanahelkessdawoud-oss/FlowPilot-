# ENVIRONMENT_CHECK (Updated — WSL2 Ubuntu 26.04.1 LTS Ready)

All required compilers, libraries, testing frameworks, and debugging tools are installed and verified inside WSL2 Ubuntu via `./scripts/check_env.sh`:

| Tool / Library | Status | Installed Version |
|----------------|--------|-------------------|
| WSL2 Ubuntu | ✅ Ready | Ubuntu 26.04.1 LTS (WSLg `DISPLAY=:0`, `WAYLAND_DISPLAY=wayland-0`) |
| GCC (C17) | ✅ Ready | 15.2.0 |
| CMake & CTest | ✅ Ready | 4.2.3 |
| Ninja | ✅ Ready | 1.13.2 |
| GTK4 (`gtk4`) | ✅ Ready | 4.22.4 |
| GLib / GIO (`glib-2.0`, `gio-2.0`) | ✅ Ready | 2.88.0 |
| JSON-GLib (`json-glib-1.0`) | ✅ Ready | 1.10.8 |
| SQLite3 (`sqlite3`) | ✅ Ready | 3.46.1 |
| Check (`check`) | ✅ Ready | 0.15.2 |
| GDB | ✅ Ready | 17.1 |
| Valgrind | ✅ Ready | 3.26.0 |
| `strace` | ✅ Ready | `/usr/bin/strace` |
| `clang-format` | ✅ Ready | `/usr/bin/clang-format` |
| Git | ✅ Ready | 2.53.0 |
