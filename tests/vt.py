#!/usr/bin/env python3
# vt.py - a minimal-but-correct vt100/ANSI screen emulator for the
# display-bug checks: replays a captured pty log (expect's output) and
# prints the resulting screen, one row per line, e.g.:
#     TERM=vt100n expect ... 2> session.log
#     python3 tests/vt.py session.log
# Handles CUP, CUU/CUD/CUF/CUB, VPA/HPA, ED, EL, SGR (ignored),
# CR/LF/BS and printables. Pairs with tests/vt100n.terminfo (no
# hardware scroll, so the replay shows the plain cell writes).
# --size=ROWSxCOLS replays at another geometry (the resize tests).
import sys, re
W, H = 80, 24
for a in sys.argv[1:]:
    if a.startswith('--size='):
        _h, _w = a[len('--size='):].split('x')
        H, W = int(_h), int(_w)
data = open(sys.argv[1], 'rb').read().decode('latin1')
show_cursor = '--cursor' in sys.argv
scr = [[' '] * W for _ in range(H)]
r = c = 0
i = 0
while i < len(data):
    ch = data[i]
    if ch == '\x1b':
        m = re.match(r'\x1b\[([0-9;?]*)([A-Za-z])', data[i:])
        if m:
            params, cmd = m.group(1), m.group(2)
            ps = [int(x) for x in params.split(';') if x.isdigit()]
            if cmd == 'H':
                # Clamped: a replay of a resize session contains
                # writes at bigger geometries; they clip.
                r = min(H - 1, max(0, (ps[0] - 1) if len(ps) > 0 else 0))
                c = min(W - 1, max(0, (ps[1] - 1) if len(ps) > 1 else 0))
            elif cmd == 'J':
                mode = ps[0] if ps else 0
                if mode == 0:		# Cursor to end of display
                    for x in range(c, W):
                        scr[r][x] = ' '
                    for y in range(r + 1, H):
                        scr[y] = [' '] * W
                elif mode == 1:		# Start to cursor
                    for y in range(0, r):
                        scr[y] = [' '] * W
                    for x in range(0, c + 1):
                        scr[r][x] = ' '
                else:			# 2 (or default): whole screen
                    scr = [[' '] * W for _ in range(H)]
            elif cmd == 'K':
                mode = ps[0] if ps else 0
                if mode == 0:		# Cursor to end of line
                    for x in range(c, W):
                        scr[r][x] = ' '
                else:			# 1: start of line to cursor
                    for x in range(0, c + 1):
                        scr[r][x] = ' '
            elif cmd == 'd':		# VPA: row absolute, column kept
                r = min(H - 1, (ps[0] - 1) if ps else 0)
            elif cmd == 'G':		# HPA: column absolute, row kept
                c = min(W - 1, (ps[0] - 1) if ps else 0)
            elif cmd == 'A':
                r = max(0, r - (ps[0] if ps else 1))
            elif cmd == 'B':
                r = min(H - 1, r + (ps[0] if ps else 1))
            elif cmd == 'C':
                c = min(W - 1, c + (ps[0] if ps else 1))
            elif cmd == 'D':
                c = max(0, c - (ps[0] if ps else 1))
            i += m.end()
            continue
        m2 = re.match(r'\x1b[=><]|\x1b[()][A-Z0-9]', data[i:])
        if m2:
            i += m2.end()
            continue
        i += 1
        continue
    if ch == '\r':
        c = 0
    elif ch == '\n':
        r = min(H - 1, r + 1)
    elif ch == '\b':
        c = max(0, c - 1)
    elif ch >= ' ':
        scr[r][c] = ch
        c = min(W - 1, c + 1)
    i += 1
if show_cursor:
    # The hardware cursor's resting place (1-based): the replay tracks
    # CUP and the relative moves (CR/CUD/...) alike.
    print('cursor: %d %d' % (r + 1, c + 1))
else:
    for row in scr:
        print('|' + ''.join(row).rstrip() + '|')
