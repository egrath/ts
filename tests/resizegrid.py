#!/usr/bin/env python3
"""tests/resizegrid.py - drive TextStar through real terminal resizes.

Spawns build/ts on a pty, applies TIOCSWINSZ at chosen moments, drives
keystrokes, and replays the captured output through tests/vt.py,
asserting the screen at each size. Scenarios:

  A  width grow 80->100: the ruler/status span the new width
  B  height grow 24->40: the view fills downward ([EOF] row appears)
  C  height-only shrink 40->24: the tracked painters still repaint
     (the change-tracker skip regression) and the view re-clamps
  D  shrink past the cursor: the view re-centers on the cursor's line
  E  sub-80 width: silent accept, the editor stays alive
  F  resize while the help overlay is up: deferred via wait_key's
     owed mark, applied at the next display cycle
  G  the drag storm: rapid resizes collapse into one coherent screen

Usage: python3 tests/resizegrid.py [path-to-ts-binary]
The harness is environment-sensitive (pty timing); it is the dedicated
instrument for the resize feature, not part of smoke.sh.
"""
import fcntl
import os
import pty
import select
import struct
import subprocess
import sys
import termios
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TS = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./build/ts")
T = "/tmp/ts_resizegrid.%d" % os.getpid()
FAILS = []

BIG = os.path.join(T, "resizegrid-test.txt")
os.makedirs(T, exist_ok=True)
with open(BIG, "w") as f:
    for i in range(1, 31):
        f.write("line%02d of thirty\n" % i)

out = bytearray()


def setsize(fd, rows, cols):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))


def spawn(fname, rows, cols):
    master, slave = pty.openpty()
    setsize(slave, rows, cols)
    pid = os.fork()
    if pid == 0:
        os.setsid()
        fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
        os.dup2(slave, 0)
        os.dup2(slave, 1)
        os.dup2(slave, 2)
        if slave > 2:
            os.close(slave)
        os.close(master)
        os.environ["TERM"] = "xterm"
        os.execv(TS, [TS, fname])
    os.close(slave)
    return pid, master


def pump(fd, quiet=0.45):
    """Read until the output stays quiet; append to the capture."""
    while True:
        r, _, _ = select.select([fd], [], [], quiet)
        if not r:
            return
        try:
            chunk = os.read(fd, 65536)
        except OSError:
            return
        if not chunk:
            return
        out.extend(chunk)


def send(fd, data):
    try:
        os.write(fd, data)
    except OSError:
        pass


NUDGE = b"\x11 "          # ^Q then space: the menu break, no state change


def resize(fd, rows, cols):
    """Apply a resize and guarantee it is processed (live if the
    library wakes the blocked read, else at the nudge keystroke)."""
    before = len(out)
    setsize(fd, rows, cols)
    pump(fd, 0.7)
    live = len(out) > before
    send(fd, NUDGE)
    pump(fd, 0.7)
    return live


def screen(tag, rows, cols):
    path = os.path.join(T, tag + ".log")
    with open(path, "wb") as f:
        f.write(bytes(out))
    txt = subprocess.run(["python3", os.path.join(HERE, "vt.py"),
                          path, "--size=%dx%d" % (rows, cols)],
                         capture_output=True, text=True).stdout
    return txt


def check(name, cond):
    print(("ok   - " if cond else "FAIL - ") + name)
    if not cond:
        FAILS.append(name)


def alive(pid):
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def ruler_len(txt):
    rows = txt.split("\n")
    return len(rows[1]) if len(rows) > 1 else 0


pid, fd = spawn(BIG, 24, 80)
pump(fd, 0.9)
base = screen("base", 24, 80)
check("base: the editor is up at 24x80", "resizegrid-test.txt" in base)
check("base: the view shows 22 rows (line22 in, line23 out)",
      "line22" in base and "line23" not in base)
check("base: [EOF] not visible (row 31 beyond the view)",
      "[EOF]" not in base)

# A: width grow
n_before = len(out)
live = resize(fd, 24, 100)
delta = bytes(out[n_before:])
a = screen("A", 24, 100)
check("A: width grow to 100 (ruler spans it)", 95 <= ruler_len(a) <= 104)
check("A: status still shows the file", "resizegrid-test.txt" in a)
check("A: the clearok reflush is in the stream (full clear after resize)",
      b"\x1b[2J" in delta)
print("     (live repaint without a keystroke: %s)" % ("yes" if live else "no"))

# B: height grow
resize(fd, 40, 100)
b = screen("B", 40, 100)
check("B: height grow to 40 (line25 and the [EOF] row appear)",
      "line25" in b and "[EOF]" in b)

# C: height-only shrink (the tracked-painter regression)
resize(fd, 24, 100)
c = screen("C", 24, 100)
check("C: height-only shrink still paints the ruler (the tracker fix)",
      ruler_len(c) >= 95)
check("C: the status is painted", "resizegrid-test.txt" in c)
check("C: the view re-clamped (line23 out again)",
      "line22" in c and "line23" not in c)

# D: shrink past the cursor
send(fd, b"\x11I20\r")            # ^Q I 20 RETURN: goto line 20
pump(fd, 0.7)
resize(fd, 10, 100)
d = screen("D", 10, 100)
check("D: shrink past the cursor re-centers (line20 visible)",
      "line20" in d and "L 20" in d.replace("  ", " "))

# E: sub-80 width, silent accept
resize(fd, 10, 60)
e = screen("E", 10, 60)
send(fd, b"x")                    # still editable
pump(fd, 0.5)
check("E: sub-80 accepted silently, the editor stays alive", alive(pid))
send(fd, b"\x11R")                # ^Q R: still navigable
pump(fd, 0.7)
e2 = screen("E2", 10, 60)
check("E: navigation works at 60 cols (L 1 in the status)",
      "L 1" in e2.replace("  ", " "))
resize(fd, 24, 100)                # restore above the help's threshold
pump(fd, 0.7)

# F: resize while the help overlay is up (the owed mechanism).
# The resize is NUDGE-FREE: the helper's nudge (^Q) would hit the
# help's own menu-key case (quick_hlp) and mis-route the dismissal
# key into key_scan as a typed RETURN.
send(fd, b"\n")                   # ^J: the main help opens
pump(fd, 0.7)
helpshot = screen("F0", 24, 100)
check("F: the help overlay is up", "MAIN HELP" in helpshot)
setsize(fd, 24, 110)              # the resize lands DURING the help
pump(fd, 0.6)
send(fd, b"\r")                   # RETURN dismisses the help
pump(fd, 0.9)
f = screen("F", 24, 110)
check("F: the deferred resize applied after dismissal (ruler at 110)",
      105 <= ruler_len(f) <= 114)
check("F: the help is gone, the text is back", "line01" in f)

# G: the drag storm
for i in range(8):
    setsize(fd, 25 + i, 110)
    time.sleep(0.05)
send(fd, NUDGE)
pump(fd, 1.0)
g = screen("G", 32, 110)
check("G: the storm collapses into a coherent screen (alive, ruler OK)",
      alive(pid) and ruler_len(g) >= 105)

# H: typing interleaved with resizes at drag cadence (the mid-update
#    race class: SIGWINCH landing during doupdate), with a shrink-
#    then-grow in the mix; the settled screen must be pristine.
resize(fd, 24, 100)
send(fd, b"\x11R")                 # ^Q R: top
pump(fd, 0.5)
send(fd, b"abc")
for i in range(12):
    send(fd, b"x")                 # keystroke
    setsize(fd, 26 - i, 80 + i)    # resize (shrinks, then grows width)
    time.sleep(0.03)
send(fd, b"def")                   # more typing through the storm
pump(fd, 0.8)
send(fd, NUDGE)                    # settle
pump(fd, 1.0)
h = screen("H", 15, 91)
check("H: typing through the resize storm survives (text intact)",
      "abcxxxxxxxxxxxxdefline01" in h)
check("H: no stale [EOF] fragments (the marker is off-screen here)",
      h.count("[EOF]") == 0)
check("H: no garbage rows (the view is exactly lines 1-13)",
      h.split("\n")[3:15]
      == ["|line%02d of thirty|" % i for i in range(2, 14)])
check("H: the editor is alive after the dance", alive(pid))

# I: the height-growth past the do_alloc padding (the SIGBUS class:
#    the paint walk must terminate at the padding's NUL and the rows
#    below the marker paint blank)
resize(fd, 60, 100)
i_scr = screen("I", 60, 100)
check("I: grow to 60 rows survives (the walk parks at the NUL)",
      alive(pid))
check("I: exactly one [EOF], at row 31",
      i_scr.count("[EOF]") == 1)
i_rows = i_scr.split("\n")
i_marker = i_rows.index("|[EOF]|") if "|[EOF]|" in i_rows else -1
check("I: rows below the marker paint blank",
      i_marker != -1 and all(row == "||" for row in i_rows[i_marker + 1:59]))

# J: the stacked [EOF] fix (the vertical replication): a last line
#    whose inline marker reaches the window's right edge - next_line
#    parks at txt_end and the next row re-painted the marker there,
#    every row down the page
resize(fd, 24, 47)                 # narrow: the marker's ']' crosses the edge
send(fd, b"\x11C")                 # ^Q C: the end of the file
pump(fd, 0.5)
send(fd, b"the last line of twentyseven")   # 29 chars: the marker at col 46-50
pump(fd, 0.7)
j_scr = screen("J", 24, 47)
check("J: the marker renders once at the edge (no stacked duplicates)",
      j_scr.count("[E") == 1)
check("J: the editor survives the narrow render", alive(pid))

# K: the ^J / ^K I size denial below 80x24
resize(fd, 24, 70)                 # below 80 cols
send(fd, b"\x0bI")                 # ^K I: the denial
pump(fd, 0.7)
k1 = screen("K1", 24, 70)
check("K: ^K I refused below 80 cols",
      "window too small for information" in k1)
send(fd, b" ")                     # the warning's dismissal key
pump(fd, 0.5)
resize(fd, 22, 100)                # below 24 rows
send(fd, b"\n")                    # ^J: the denial
pump(fd, 0.7)
k2 = screen("K2", 22, 100)
check("K: ^J refused below 24 rows", "window too small for help" in k2)
send(fd, b" ")                     # the warning's dismissal key
pump(fd, 0.5)
resize(fd, 24, 100)                # restored
send(fd, b"\x0bI"); pump(fd, 0.7)
k3 = screen("K3", 24, 100)
check("K: ^K I works at size", "Memory usage" in k3)
send(fd, b" ")                     # dismiss the info screen
pump(fd, 0.7)

# quit (the typing modified the buffer: the abandon prompt answers y)
send(fd, b"\x0bq")
pump(fd, 0.5)
send(fd, b"y")
pump(fd, 0.7)
try:
    os.close(fd)
except OSError:
    pass

print("---")
if FAILS:
    print("resizegrid: %d FAILED: %s" % (len(FAILS), ", ".join(FAILS)))
    sys.exit(1)
print("resizegrid: all checks passed")
