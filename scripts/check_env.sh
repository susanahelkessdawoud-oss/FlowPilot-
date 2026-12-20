#!/usr/bin/env bash
# Reports presence/versions of FlowPilot build and dev dependencies.
for p in gtk4 glib-2.0 gio-2.0 json-glib-1.0 sqlite3 check; do
  printf '%-14s ' "$p"; pkg-config --modversion "$p" 2>&1 | head -1
done
for t in gcc cmake ctest ninja make gdb valgrind strace clang-format pkg-config git; do
  printf '%-14s ' "$t"; command -v "$t" || echo MISSING
done
lsb_release -d 2>/dev/null
echo "DISPLAY=$DISPLAY WAYLAND_DISPLAY=$WAYLAND_DISPLAY"
