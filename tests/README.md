# tests/

- `smoke.sh` — the pty-driven smoke tests (`sh tests/smoke.sh`, expect +
  xxd + python3): nine round-trip tests against `build/ts`, run after
  every change. Tests 8 and 9 check the SCREEN (the vt.py replay
  below), not just the saved files — 9 is the place-marker grid
  (drop, the ride, death by deletion with the bell as the witness).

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
file's bytes. `vt.py --size=ROWSxCOLS` replays at another geometry
(the resize sessions), handles VPA/HPA row/column addressing, and
clamps writes beyond the replayed screen (a resize capture contains
writes at several geometries).

- `resizegrid.py` — the terminal-resize instrument (the dedicated
  grid for the resize feature): spawns `build/ts` on a pty, applies
  real `TIOCSWINSZ` at chosen moments, drives keystrokes and asserts
  the replayed screen at each size — width grow, height grow, the
  height-only shrink (the tracked-painter regression), shrink past
  the cursor, the sub-80 silent accept, the resize-during-help
  deferral, and the drag storm. Run under the ASan/UBSan build too.
  Environment-sensitive (pty timing) — a dedicated instrument, not
  part of smoke.sh.

## The cursesX stub gate

- `ultrix-stubs/curses.h` — a minimal DEC cursesX-shaped header:
  enough of ULTRIX's real declarations for `io_curses.c` to compile
  under `-DULTRIX` off-hardware (the 2026-11-30 one-off syntax gate,
  made permanent as `make ultrixcheck` — the vmscheck lesson: an
  `#ifdef` arm that no gate compiles is a chimera blind spot). The
  behavioral truth stays the maintainer's ULTRIX hardware pass.

## The OpenVMS test suite

The VMS backend (`src/io_vms.c`) cannot run on the development
machine, so its verification is split in three:

- `vms-stubs/` — DEC-shaped stub headers that let the backend
  compile off-hardware. `smgdef.h`'s `SMG$K_TRM_*` values are the
  ones MEASURED on the target by the probe's `trm_report`
  (2026-12-12), so the local gate checks the key translation's
  real semantics; the unmeasured names stay as marked placeholders.

- `vmsprobe.c` — the on-target instrument: the terminal raw-mode
  configuration with read-back verification, the SMG ladder, the
  overlay tests, the raw-byte ladder, the control-key sweep with
  the failed-read recovery test — every condition value reported
  as it happens. Build with `$ MMS [.BUILD_VMS]VMSPROBE.EXE` (see
  `DESCRIP.MMS`); the file's header comment is the runbook.

- `vms-flow.c` — the backend's session state-machine test, built
  and RUN by `make vmscheck` against the stubs: it `#include`s the
  backend to reach its statics and pins the prompt overlay's
  open/teardown/re-create lifecycle, the chained-message rule and
  the newline semantics (20 checks). A link-only gate cannot see
  dead control flow — this test can.

- `amigaprobe.c` — the Amiga instrument (AmigaOS 2.0+/V36): the
  custom screen + borderless window at the backend's exact
  geometry (the drag bar included), the V36 soft styles (bold =
  the overprint, underline), the pen-swap reverse, the RectFill
  clears, the COMPLEMENT cell cursor, DisplayBeep, and a 32-key
  sweep printing every key's RAW code + qualifier + MapRawKey
  bytes as pressed (the Ctrl+letter -> 0x01-0x1A question, the
  fixed raw codes above 0x40). Cross-built by `make -f
  Makefile.amiga probe`; run under FS-UAE (Kickstart 2.04) or
  the hardware; the durable summary prints on the launching
  console.
