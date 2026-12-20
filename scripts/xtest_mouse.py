#!/usr/bin/env python3
"""Inject real X11 pointer events through the XTEST extension (ctypes only, no extra packages).
Usage: xtest_mouse.py click X Y | drag X1 Y1 X2 Y2 | move X Y     (DISPLAY must be set)
Used by scripts/gui_mouse_test.sh to verify FlowPilot's mouse handling on a (virtual) X display."""
import ctypes, sys, time

x11 = ctypes.CDLL("libX11.so.6")
xtst = ctypes.CDLL("libXtst.so.6")
x11.XOpenDisplay.restype = ctypes.c_void_p
x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
dpy = x11.XOpenDisplay(None)
if not dpy:
    sys.exit("cannot open DISPLAY")


def move(x, y):
    xtst.XTestFakeMotionEvent(ctypes.c_void_p(dpy), -1, int(x), int(y), 0)
    x11.XFlush(ctypes.c_void_p(dpy))
    time.sleep(0.05)


def button(down):
    xtst.XTestFakeButtonEvent(ctypes.c_void_p(dpy), 1, 1 if down else 0, 0)
    x11.XFlush(ctypes.c_void_p(dpy))
    time.sleep(0.08)


cmd, a = sys.argv[1], [float(v) for v in sys.argv[2:]]
if cmd == "move":
    move(a[0], a[1])
elif cmd == "click":
    move(a[0], a[1]); button(True); button(False)
elif cmd == "drag":
    move(a[0], a[1]); button(True)
    steps = 12
    for i in range(1, steps + 1):
        move(a[0] + (a[2] - a[0]) * i / steps, a[1] + (a[3] - a[1]) * i / steps)
    button(False)
else:
    sys.exit("unknown command")
