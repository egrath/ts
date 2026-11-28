# tests/

- `smoke.sh` — the pty-driven smoke tests (`sh tests/smoke.sh`, expect +
  xxd): seven round-trip tests against `build/ts`, run after every
  change.

## Display-verification tooling

The editor's screen bugs (stale rows, desyncs) are invisible in the
saved files — the buffer stays correct while the *terminal screen*
desyncs. Two tools reproduce and inspect the real screen state:

- `vt100n.terminfo` — a vt100 terminfo with the hardware-scroll
  capabilities (`csr`, `ri`) stripped. ncurses' `doupdate` scroll
  optimization (idlok) hardware-scrolls diffs on capable terminals and
  can mask display bugs that appear on the Pi console or PDCurses.
  Install with `tic tests/vt100n.terminfo` (→ `~/.terminfo`), then run
  the editor with `TERM=vt100n`.

- `vt.py` — a minimal ANSI screen emulator: replays a captured pty log
  and prints the resulting screen, row by row:

      TERM=vt100n expect ... 2>session.log
      python3 tests/vt.py session.log

Typical workflow: capture the session with `expect` under
`TERM=vt100n`, replay with `vt.py`, and compare against the saved
file's bytes.
