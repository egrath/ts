# AGENTS.md

Notes for AI agents (and humans) working on TextStar. Keep this current: whenever a
change introduces a new convention, decision, or known issue, record it here.

## What this is

TextStar — a curses text editor with WordStar-style
keybindings, originally written 1992–1995 by Point to Point Communications as
SUE ("Simple Unix Editor") for
old Unices (ULTRIX, AIX, SVR3/4). This fork modernizes it to build warning-free
with modern compilers (macOS clang, Linux gcc) while keeping behavior identical.

Already removed vs. the original: F-key mode, novice mode, environment-variable
configuration, color support. Added: line/column indicator in the status
line, the tab ruler below it (with WordStar-style L/R margin marks),
auto-indent on RETURN and ^N, HOME/END line keys.

## Source map

| File | Contents |
|---|---|
| `src/ts.c` | Global variable definitions, `main()`, `do_alloc()` (buffer mgmt), `edit_init()`, `edit_exit()` |
| `src/data.c` | Text-buffer primitives over the gap: `start_line`, `next_line`, `new_line`, `column`, `text_move`, `line_y`, `move_x`, `move_y`, `move_ptr`, `strtoup`, `invert`, `undel`, `undel_save` |
| `src/display.c` | All curses output: status/prompt windows, the tab ruler (`ruler_paint`), `dsp_line`/`disp_page`/`display()`, help screens (`do_help`), `xw_printw`, `prompt_st`/`prompt_key` input |
| `src/funcs.c` | Editor commands: find/replace, reform, save/load (`save`/`load`), block ops (`block_funcs`), `add_text`, deletions, `do_shell`, `ts_abort` (signal handler) |
| `src/command.c` | Input dispatch: `key_scan` and the ^Q/^K/^O menus (`q_key`/`k_key`/`o_key`), SIGALRM trampolines for the timed help screens |
| `src/ts.h` | Shared types, globals (`extern`), full C89 prototypes |
| `src/version.h` | Version string |
| `Makefile.wcc` | OpenWatcom build for DOS (DOS/4GW + PDCurses) |
| `Makefile.mingw` | mingw-w64 cross-build for Windows (PDCurses wincon) |
| `docs/reference.txt` | User-facing command reference (all keys and menus). **Keep this current**: every new or changed command goes in here |
| `docs/help/` | The help-screen sources (`main/q/k/o.txt`, 12 rows, hand-aligned for 80 columns, backquote = bold) + `regen.sh`, which regenerates display.c's marked table block — edit the `.txt`, run the script, build. **Alignment rule: the renderer consumes each backquote pair (2 columns), so every bold span before a token shifts that token's rendered column LEFT by 2 — the file's spaces must compensate per row** |
| `_original/sue07i.tgz` | Pristine 0.7i sources, reference only |

Object files and the executable are built into `build/` (UNIX) and
`build.dos/` (DOS).

### Core data structure: gap buffer

Text lives in one malloc'd area as two segments with the **gap** between them
(`gap_beg`/`gap_end`); the cursor sits in the gap. Block markers (`blk_beg`/`blk_end`
and the `t*` temporaries) must "jump the gap" when the gap moves past them.
`txt_beg`/`txt_end` bound the buffer; the buffer ends with an `[EOF]`
marker and trailing newlines so all of the text can be treated as a string.
`txt_beg` holds a reserved SENTINEL newline that is never part of the user's
text (`save_fname()` saves from `txt_beg + 1`); backward scans stop on it.
A new file starts truly empty (no user text): the `[EOF]` marker sits alone
on the first row and an untouched save writes 0 bytes. A file ends with a
newline only when RETURN was typed at its end - the marker then trails the
last line inline. The marker itself can never be deleted (`del_right()`
refuses at `txt_end`), and `reform()` never joins the newline directly
before it away - the reflow is automatic and must not eat a trailing
newline the user typed with RETURN, while `^G` (an explicit action) may
delete it. Every
forward cursor scan is bounded by `txt_end` (`move_y()`, `line_y()`), so the
cursor clamps at the marker start and nothing can be written behind it.

## Build

- **UNIX/macOS/Linux**: plain `make` builds `build/ts`.
- **DOS** (OpenWatcom, DOS/4GW 32-bit flat, PDCurses):
  `source ~/opt/openwatcom/env.txt && wmake -f Makefile.wcc`
  builds `build.dos/ts.exe` (`wmake -f Makefile.wcc clean` cleans).
- **Windows** (mingw-w64 cross-compile from macOS, PDCurses wincon
  driver at `~/opt/pdcurses.mingw`): `make -f Makefile.mingw` builds
  `build.mingw/ts.exe`. Built after every source change, like the
  other gates. `-DDOS` selects the Windows-correct DOS-guarded code
  paths (COMSPEC, TEMP, MSDOS file mode, backslash handling).
- Requirements: a C89 compiler and curses (ncurses on UNIX, PDCurses
  on DOS and Windows — `~/opt/pdcurses`, library `dos/pdcurses.lib`,
  and `~/opt/pdcurses.mingw`, library `wincon/pdcurses.a`).
- Flags: `-O2 -std=c89 -Wpedantic -Wall -Werror` — **zero warnings is a hard
  requirement**; do not weaken the flags to hide problems (the mingw gate
  adds `-Wextra` and `-DDOS`).
- DOS CFLAGS: `-bt=dos4g -mf -dDOS -wx -zq -oneatx` (plus the PDCurses/src
  include paths) — the optimizer set for 386+ systems. Note: `-3 -s` were
  tried on top (`-3` explicit 386 codegen, `-s` no stack checks) and
  **reverted** — the binary built with them hung at startup on DOSBox and a
  real 386; faster DOS startup flags remain a pending idea. PDCurses' own
  library is built with the same `-oneatx`.
- `EFLAGS` (currently `-DUNIX -D_DEFAULT_SOURCE`) and `LFLAGS` (`-lncurses`)
  are the override points for other targets.
- `make clean` empties `build/` but keeps the directory; `make install`
  strips + moves the binary to `BINDIR`.
- Smoke tests: `sh tests/smoke.sh` (expect + xxd) — runs seven pty-driven
  round-trip tests against `build/ts`; run after every change.
- Display verification: `tests/vt100n.terminfo` (a vt100 terminfo with
  `csr`/`ri` stripped — install with `tic tests/vt100n.terminfo`, run
  the editor with `TERM=vt100n`) and `tests/vt.py` (a minimal ANSI
  screen emulator: replays a captured pty log, prints the screen row
  by row). See tests/README.md — display bugs are invisible in the
  saved files, only the screen desyncs.
- **Future targets: Windows, Macintosh, Linux** — and Solaris should
  "come free" if it compiles cleanly on the others (UNIX, DOS and ULTRIX
  are done). Add no per-platform
  `#ifdef`s beyond the platform trio (`UNIX`/`DOS`/`ULTRIX`) and the
  `KEY_RESIZE` capability check — feature flags (`DEBUG`, `TRACE`,
  `LOOKBUSY`) were removed entirely in the cleanup; do not reintroduce
  them.
- **New files are saved with the platform's line endings** (DOS: CRLF,
  UNIX: LF); `-d`/`-m`/`-u` override, and loaded files keep their detected
  endings (the file is never rewritten to a different style than it had).
- **ULTRIX**: `make` detects the OS via `uname -s` and adds `-DULTRIX` —
  the build then uses DEC's extended curses (`cursesX.h`), emulates the
  extended key codes ULTRIX curses lacks (those switch cases stay dead),
  runs monochrome (ULTRIX curses has no color API), and carries a full
  block of curses prototypes in `ts.h` — ULTRIX cursesX.h declares
  almost nothing (only `initscr`/`newwin`/`subwin`/`newpad`,
  `longname`/`erasechar`/`killchar`, `wgetch`/`newterm`, plus macros).
  Sets `CC = gcc`. Needs GNU make on ULTRIX. Build and runtime verified
  by the maintainer on real hardware. (ULTRIX unistd.h also does not
  declare `getopt` or its variables — irrelevant now: TextStar has no
  `getopt` dependency at all, see the decisions log.)
- **Runtime verification**: the UNIX build is smoke-tested on macOS; the
  DOS build (`build.dos/ts.exe`) is confirmed working on real DOS by the
  maintainer; the ULTRIX build is confirmed compiling and running on real
  ULTRIX hardware. Linux compiles clean but is untested.

## Conventions / hard rules

- **Always push after committing.** Every `git commit` is immediately
  followed by `git push` to the upstream remote — a commit left unpushed
  is considered unfinished work.
- **Two-compiler gate**: every change is verified with BOTH `make`
  (cc/clang) and `make gcccheck` (Homebrew gcc-16, more pedantic than
  clang — catches format-sizing and allocation issues clang misses) —
  zero warnings on both, alongside the DOS/Watcom gate.
- **DOS compatibility is mandatory for every change.** POSIX-only functions
  (`alarm`, `kill`, `popen`, `setuid`/`setgid`, `SIGHUP`/`SIGQUIT`/`SIGSYS`/
  `SIGBUS`) must be guarded with `#ifdef UNIX`; DOS-specific code (COMSPEC,
  TEMP/TMP save dir) with `#ifdef DOS`. Both builds (`make` and
  `wmake -f Makefile.wcc`) must stay warning-free. Also mind the macro
  namespaces: `<term.h>`/PDCurses define terminfo capability and `KEY_*`
  macros, and the platform defines themselves (`-DUNIX`/`-dDOS`) — which is
  why the `enum filemodes` members are `MODE_UNIX`/`MODE_MSDOS`/
  `MODE_MACINTOSH`.
- **No `getopt()` dependency.** Command-line parsing is the built-in parser
  in `main()` (cluster flags b/d/m/u, `-s`/`-t` with attached values). Do not
  reintroduce `getopt()`/`optarg`/`opterr`/`optind` anywhere: the Watcom clib
  getopt hangs with an empty command line on DOS, and ULTRIX's minimal
  unistd.h does not declare it.
- **Strict C89, no GNU extensions.** Function definitions in prototype form;
  all declarations at the top of a block.
- Single-file helpers are `static` and kept out of `ts.h` (currently:
  `test`, `count_lf`, `jumpmark_fwd`, `jumpmark_bwd`, `dsp_line`,
  `disp_page`, `status_linecol`, `status_macro`, `ruler_paint`, `help_line`,
  `overwrite_query`, `macro_drain`, `macro_pass_end`, `blk_clamp`,
  `shell_escape`, `do_alloc` - and
  the `alarm_*_hlp` trampolines, covered by their own rule below;
  new static helpers belong in this list).
- Format-string helpers: `stat_print` and `status` have fixed argument lists
  (call sites pass `NULL` for unused trailing args); `xw_printw` and `prompt`
  are variadic (`...` + `<stdarg.h>`, C89-standard) because several call sites
  legitimately pass `int`/`long` printf-arguments (`baudrate()`, `txt_x`,
  `tabdef`, memory sizes) that a `char *` parameter cannot carry. Both format
  via `vsprintf` into local buffers. `prompt_st` keeps fixed args; its three
  int-substituting call sites pre-format the prompt string first.
- Signal handlers must have `void f(int)` signatures; the no-argument help
  routines get static trampolines (`alarm_*_hlp`) in `command.c`.
- No deprecated APIs: crash-save filenames are generated with `getpid()`-based
  unique names instead of `tempnam()`.
- **Monochrome only — no color support.** The color code (has_colors/
  start_color/init_pair, the `-b` flag) was removed: the display uses the
  fixed `*_VIDEO` attributes (A_UNDERLINE/A_BOLD) on every platform. Do not
  reintroduce curses color calls.
- **Code style** (do not mix styles):
  - Allman braces: every `{` / `}` on its own line — functions, `if`/`else`,
    `switch`, loops, `struct`/`enum`. `else` on its own line.
  - Always brace single-statement `if`/`else`/`for`/`while` bodies.
  - Floating asterisk in return types (`char * function (…)`); asterisk glued
    to the name in parameters, locals and struct members (`char *localParam3`).
  - One space between function name and `(` in **definitions, prototypes and
    every call** — including library/curses calls (`initscr ()`).
    Exceptions: keywords (`if (...)`, `while (...)`), casts (`(chtype) keyin`),
    and function-like macro **definitions** (`#define wp1(str1) ...` — a space
    there would turn it into an object-like macro and break the build).
  - Locals at the top of the function, one blank line between the declaration
    block and the first statement.
  - `case` labels one tab deeper than `switch`, statements one deeper.
  - `return (x);` with a space; parenless `return x;` kept where it predates
    the style pass. Tabs, one per level.
  - **Function names are lower-case snake_case** (`key_scan`, `tpa_err`,
    `del_line`, `set_file_mode`). Watch out: `<term.h>` pollutes the
    namespace with terminfo capability macros (`insert_line`, `delete_line`,
    `set_tab`, ...) — a new name must not collide (that is why the insert-a-
    newline function is `insert_newline`).
  - **Function documentation**: every function definition carries a
    `#`-bordered block directly above it, with the signature repeated
    inside and the sections `purpose:` (always), `returns:` (omit for
    void), `parameters:` (omit when none) and `notes:` (only when it
    aids understanding). Everything else — variables, constructs, file
    banners — uses plain `/* ... */` comments. Never `//`. Template:

        /* ###################################################################
         * int xyz (int x, char y)
         * purpose:
         *     What the function does; can span multiple lines.
         * returns:
         *     The result and what it means.
         * parameters:
         *     int x: description of x
         *     char y: description of y
         * notes:
         *     Anything a reader needs beyond the above.
         * ################################################################### */

    New or changed functions must adhere to this style.
- `wp1`–`wp4` macros wrap `xw_printw`; keep their args in sync with
  `xw_printw`'s signature.

## Decisions log

- 2026-12-08 — the version bumped to 0.9: the release carries the
  macros (^Q M/^V/^Q E with the ts_getkey funnel, the type-ahead
  suppression, the buffer-full and error-prefix stops), the three
  display fixes from the hardware pass (the last-line whole-row
  render, next_line's txt_end bound, the strict gap-skip), the
  clamped-Down no-op at the last line, and the help screens'
  macro entries. Verified: the info screen renders
  "TextStar, version 0.9".

- 2026-12-08 — the clamped Down at the last line is a NO-OP (the
  maintainer's fourth report: after a macro's Tab + ^Q S + Down
  replayed onto the marker row, the cursor displayed at column 1
  but ^G did nothing and a typed 'x' appeared directly before the
  [EOF] marker - the status lied about the insert position).
  THE ROOT (in move_x, 1995 code + the inline-marker model, not a
  macro regression - the manual Down at the last line does it
  too): the last line is unterminated, so new_line's forward scan
  hits the txt_end bound and returns 0 shifts with txt_ptr =
  txt_end - the line's END; move_x moved the gap there anyway
  (the insert position = directly before the [EOF] marker), and
  the column restore line_y(old_y) early-returned (move_x
  pre-sets txt_y = 1, and line_y(1) with col == txt_y does
  nothing; its forward-only scan could not recover from txt_end
  anyway). The gap and the displayed column diverged: the status
  showed C 1 while gap_end sat at txt_end. THE FIX: when
  new_line shifts nothing for a downward request, move_x returns
  immediately - the Down at the last line is a WordStar no-op,
  gap and column both untouched. The Up clamp is unaffected (its
  column restore walks forward from the line start, which works).
  Verified: the maintainer's exact scenario (the macro, two
  replays, ^G deletes the tab, 'x' lands at the cursor, the file
  = "\\ttest\\nx\\t"), the four gates + smoke 7/7, the
  16-scenario grid.

- 2026-12-08 — the help screens adopted (the maintainer's edits to
  docs/help, integrated on master directly): the main help's MISC
  column gains `^V` replay macro; the ^Q screen gains the MACRO
  section (`^QM` record, `^QE` replay macro) with the header at the
  SEARCHING column (24) and the entries at 20. THE BACKTICK RULE
  (three round-trips to learn): the renderer consumes each
  backquote pair, so a row's rendered columns sit LEFT of the
  file's columns by 2 per preceding bold span — aligning by eye
  from the rendered screen and copying space counts between rows
  with different span counts lands the new entries off by 2-4.
  The rendered screen is the ground truth: measure with
  tests/vt.py (mind the '|' border: +1 on its indexes).
  Verified: both screens render at their rows, the bold scope
  exact per key (the raw SGR scan: every key bold once, the
  section headers and descriptions plain), the build clean,
  smoke 7/7.

- 2026-12-08 — Macros: ^Q M records, ^V replays once, ^Q E replays
  N times or "*" (until end-of-text/first error) - the maintainer's
  spec, moved to the quick menu (the ^K-menu slots dropped). The
  architecture: ONE input funnel, ts_getkey(), wraps every key read
  (key_scan's two reads + wait_key); during a replay it serves the
  macro feed (one entry per read - menus/prompts consume their
  second keys exactly as recorded) before touching the terminal.
  Capture = the funnel's live reads; the ESC-peek's consumed
  "[ 3 ~" bytes are recorded explicitly (macro_rec) so DEL-key
  macros on kdch1-less terminfos replay faithfully. Suppression is
  the user's requirement made literal: macro_drain() discards ALL
  type-ahead at every fed read - ESC/^U abort the replay (the key
  swallowed, the macro kept); a natural end drains too, so nothing
  typed mid-replay leaks into the text. The drain peeks with a raw
  nodelay wgetch - the feed is our layer, invisible to it. The
  pass-end bookkeeping lives in ts_getkey: an exhausted feed starts
  the next pass (numbered, or "*" while gap_end < txt_end and no
  error) or ends the replay. "*" stops at the END OF A PASS that
  hit the EOF (gap_end >= txt_end) or an "error:"/"warning:"
  message - prompt_key's prefix test sets macro_errflag (the
  wording round pays off; Y/N prompts have no prefix and never
  trip it). Buffer full (1024, MACRO_MAX) auto-stops with
  "warning: macro buffer full " (prompt_key swallows the
  dismissing key). Nesting refused: ^V/^Q E during a recording are
  no-ops, and a macro can never contain one (the toggle's own keys
  are popped from the tail on stop; the pop accepts 'M'/'m' since
  the menu masks alphabetics - so a bare RETURN in the ^Q menu
  toggles the recorder too, the masking scheme's price, accepted).
  Status: the REC/PLY indicator at COLS-16, change-tracked
  (status_macro) like status_linecol; the whole line shifted one
  left per the user's layout (L/C+mode COLS-50, INS/OVR -25, MR
  -20, help -11; mar_rel and the two INS/OVR toggle sites moved
  too). ^K I gains "Macro steps: N" below Memory usage (9 fields;
  HELP_PROMPT_ROW keeps the prompt on the shared row). The macro
  state is static to display.c (the ULTRIX-shim precedent);
  key_scan sees replaying via macro_replaying() and the replayed
  ESC via macro_esc_peek() - key_scan's own terminal peek would
  swallow the abort keys ahead of the drain, so during a replay
  the lookahead reads the FEED (a recorded "[ 3 ~" replays as the
  deletion, any other fed ESC opens the menu). TWO grid lessons:
  (1) the PLY indicator lagged a keystroke after a natural end
  (the pass-end left replaying=FALSE with no repaint before the
  next blocking read) - status_macro(0) now runs in the funnel at
  the end/abort; (2) THE HARNESS: expect's `sleep` does not read
  the pty, the editor then stalls on OUTPUT backpressure mid-flow,
  and the late-arriving control keys get eaten by the drain while
  the replay is still logically on - pump the pty during waits
  (`expect -timeout N -re ".+" {}`) instead of sleeping. Also
  learned: a trailing-newline file's marker row is REACHABLE (the
  ^X-walk stops there naturally) - the genuinely unending "*"
  scenario needs a clamp-only macro (^E ^E). Verified: the
  13-scenario grid (record/^V once byte-exact, ^Q E 3, "*" at EOF,
  "*" error-stop = one pass + the dismiss-key symmetry, type-ahead
  discarded + ESC abort, REC/PLY/MR/INS layout columns, PLY lit at
  COLS-16 mid-replay, buffer-full auto-stop with the exact
  1024+swallow arithmetic (1099+1024=2123 bytes), the info screen
  line, PLY cleared after abort/natural end), smoke 7/7, the four
  gates, the ASan/UBSan pass over a mixed record/replay/abort
  session (0 findings). MERGED to master with the round
  (c9df0f9) after the maintainer's hardware pass; the help
  screens are the user's concurrent round (the ^Q screen needs
  M/E entries there).
- 2026-12-08 - the hardware-pass round on the same branch (the
  maintainer ran build/ts): TWO findings, both fixed by moving the
  end-of-replay repaint out of the funnel. (1) ^V/^Q E with
  nothing recorded beeped silently - now "warning: no macro
  defined " (prompt_key; the prefix sets macro_errflag
  harmlessly - no replay is running), and ^Q E warns BEFORE its
  count prompt (macro_replay checks up front; macro_start keeps
  the guard for ^V). (2) after a replay the hardware cursor
  stayed in the top bar: the funnel's pass-end painted the PLY
  clear (stat_print -> wrefresh(statuswin)) and then blocked on
  the live read - the only refresh in the editor with no
  display() after it to re-place the cursor. The rule now: THE
  FUNNEL NEVER PAINTS. The end handling moved to key_scan's entry
  (macro_entry()): drain (ESC/^U abort) -> the pass boundary
  (macro_pass_end, shared with the funnel's exhaustion path) ->
  return-without-reading, so the main loop's display() repaints:
  PLY clears THE MOMENT the replay ends (the user's requirement;
  the abort path included - the earlier one-keystroke lag
  accepted in discussion is gone) and the cursor lands in the
  text. The mid-iteration exhaustion (a feed that ends inside a
  menu/prompt) still ends in the funnel; display() follows in the
  same loop cycle. ts.h gains only macro_entry; the statics stay
  hidden (the AGENTS.md static list gained status_macro,
  macro_drain, macro_pass_end). Grid additions: S9 (^V empty ->
  the warning), S10 (^Q E empty -> the warning, NO prompt),
  S11 (the killed session's last CUP rests in the text area -
  vt.py cannot track the cursor, the raw log can).
- 2026-12-08 - the [EOF]-replication display bug (the same pass,
  the maintainer's second report: the TAB + ^Q S + Down macro
  replayed with the cursor walking onto the marker row renders
  "[EOF][EOF][EOF]..." horizontally). THREE facts pinned it:
  (1) the saved file is PURE TABS - the buffer never corrupts,
  the bug is display-only; (2) the instrumented dsp_line trace
  shows walks starting PAST txt_end (in the padding); (3) the
  byte dump of the render shows the final cursor placement is
  correct (relative moves) - the earlier S11 "failures" were
  three harness bugs in a row (the SIGHUP rescue's bytes in the
  log; a CUP-only grep blind to relative moves; an argv-order
  bug in the new --cursor flag). THE ROOT: the dtoeol render
  walks from gap_end (the 1995 design: the insert changed the
  line from the cursor on); on the LAST text line (no '\n'
  before txt_end) the walk crosses the [EOF] marker, and as the
  cursor ping-pongs (the clamped Down lands at txt_end, the ^Q S
  back at column 1), successive renders clear from different
  columns - each render leaves the previous one's marker cells
  stale, horizontally accumulated. THE FIX: a dtoeol/dtoeolhc
  render whose line has no '\n' before txt_end renders from the
  LINE START (start_line) - the clear and the draw cover the
  whole row. Plus two bounds in the same class:
  next_line() now actually honors its documented "or at the end
  of the text" (the forward walk was unbounded - it crossed the
  marker into the padding and returned padding addresses as
  "line starts"), and dsp_line() skips the gap BEFORE reading
  the first byte (a walk starting inside the gap rendered one
  stale byte before the jump). Verified: the repro session
  (4-line "test" file, the macro, nine ^V replays) renders one
  [EOF] at the tab stops and saves pure tabs; the four gates +
  smoke 7/7; the 16-scenario grid re-run as the dtoeol
  regression check. MERGED to master with the round (c9df0f9).
- 2026-12-08 - the cursor bug ON TOP of that fix (the
  maintainer's third report: after the first typed character the
  [EOF] marker sat at the line start with the cursor "inside"
  the marker - before the E; after "test" the render showed
  "tes[EOF]", the last character swallowed). THE ROOT: MY OWN
  gap-skip guard, off by one comparison: the guard ran BEFORE
  the draw with `line >= gap_beg`, but gap_beg is the last REAL
  text byte - the guard swallowed it and jumped to gap_end (the
  marker) a character early. The original bottom-of-loop check
  earns its `>=` honestly (it runs AFTER the byte is drawn); a
  guard that runs BEFORE the draw must be STRICT (`>`). Rule for
  the file: in dsp_line's walk, gap_beg is text (draw it),
  (gap_beg, gap_end) is stale gap bytes (skip them).
  Verified: the typing repro (fresh buffer, "test" -> renders
  "test[EOF]", cursor at C 5 before the '['), the macro repro
  (one [EOF], pure-tab file), the four gates + smoke 7/7, the
  16-scenario grid. MERGED to master with the round (c9df0f9).
  MERGED: the whole macros round fast-forwarded to master
  (c9df0f9) after the maintainer's hardware pass.

- 2026-12-01 — The reform carries the paragraph's indent (the
  maintainer's design question: ^B on a long indented line -
  indented or not? The WordStar answer: the reflow's
  continuation lines come out FLUSH, the first line's leading
  spaces are its text, no indent inference - the WordStar 4
  block indent is the ^OG paragraph-margin SETTING). The
  decision: (b) the CARRY - the 2026-12-01 wrap round
  established the block-indent semantics for the automatic
  breaks; the reform now speaks the same language (the
  WordStar-faithful flush would have made ^B destroy the
  typed block indents - the wrap and the reform would
  disagree). The round, THREE coupled changes in reform():
  (1) the carry - the break block's shift makes room for the
  newline PLUS the paragraph's leading run (computed ONCE
  before the loop from the cursor's line; the address stays
  valid: every later break lies above it) and the run is
  copied after the newline; ilen 0 = the 1995's exact
  arithmetic; (2) the break scan's floor is COLUMN-based
  (col_cnt > ilen + 1) - the indent run is never a break
  candidate; the ADDRESS-based floor was tried first and was
  WRONG: reform's text_move() (the break's gap repositioning)
  shifts the buffer and invalidates any head-computed
  address - the descent hit a garbage address inside the free
  gap and every ^B degraded to "warning: can't format text"
  (caught by the R1 grid scenario); (3) the room check
  generalizes to gap_beg + ilen + 1 >= gap_end (the shift's
  span is ilen + 1 bytes). The join phase is UNCHANGED: it
  still strips the CONTINUATION lines' indents (the
  normalizing join) - the carry re-applies the paragraph's
  run, so mixed-indent input normalizes to one block indent.
  Verified: the 4-scenario grid (the loaded long indented
  line -> "    foo bar /    baz qux"; the flush paragraph
  unchanged; the wrapped file + ^B IDEMPOTENT (the
  perfect-fit skips); the maintainer's exact ^O-X flow ->
  the carried), smoke 7/7, the four gates.
  Runtime-verified by the maintainer (including a really long
  line reflowed across multiple lines at once); merged to
  master (04ff912).

- 2026-12-02 — The ^N position dependence is BY DESIGN (the
  maintainer's question: ^N at the beginning of a line inserts
  an empty line ABOVE, at the end a line BELOW - bug or
  design?): one mechanism, split_line(keep_cursor=1), viewed
  from two positions - the newline lands at the cursor, the
  text after the cursor moves down, the cursor stays at the
  split point; at BOL the "text after the cursor" is the whole
  line (it moves down, the empty line above remains), at EOL
  it is empty (the blank line below). The WordStar ^N
  semantics ("insert a carriage return at the cursor"). The
  indented variant verified against split_line's trim rule:
  the indent stays with the text, the line above stays clean.
  Documentation only: reference.txt's ^N entry spells out both
  cases; no code change.
- 2026-12-01 — The word wrap carries the line's indent (the
  maintainer's report: RETURN obeys the auto-indent, the
  margin's automatic break did not). THREE coupled changes in
  add_text's wrap block: (1) the carry - the newline plus the
  line's leading whitespace run (byte-exact, the split_line
  convention) land before the moved word; (2) the break scan's
  lower bound becomes the line's first non-whitespace byte -
  the indent run is never a break candidate, because breaking
  inside it would re-wrap the same word on every keystroke
  (the infinite-wrap proliferation); a line whose only spaces
  are the indent's is unbreakable and takes the documented
  nowrap overflow path; (3) the gap-room check extends to
  ilen + 1 bytes - a short gap or paste mode (^Q-P, the raw
  semantic) degrades to the plain one-byte-shift break with
  no carry (the first cut of this fix skipped only the indent
  WRITE and left the stale gap bytes visible in the text -
  caught by the W5 grid scenario). Verified: the 5-scenario
  grid (the 4-space indent with two wraps and the tab indent
  with three wraps - the carried bytes exact in the saved
  files; the no-indent behavior unchanged; the unbreakable
  nowrap at 18 bytes, no infinite loop; the paste mode's
  un-indented continuation), smoke 7/7, the four gates.
  Runtime-verified by the maintainer; merged to master (e6d8770).

- 2026-12-01 — The atomic save preserves the destination's file
  mode (the maintainer's report: a 755 script became 644 on
  save). Regression from the 2026-11-22 atomic-save round: the
  temp file carries the umask default (typically 644) and the
  rename swaps the inode - the destination's mode died with its
  old inode (the pre-atomic in-place truncation kept it). Fix:
  in save()'s UNIX atomic block, stat() the destination and
  chmod() the temp file to its mode (& 07777 - the full set
  incl. setuid/setgid/sticky) BEFORE the rename - the
  destination never exists in a wrong state, the swap stays
  atomic. A stat failure = a new file: the default mode
  applies; the chmod failure is best-effort (the data save
  still succeeds). The append saves and the non-atomic
  fallback (in-place truncation) keep their inode untouched.
  DOS/Windows untouched (the block is #ifdef UNIX); ULTRIX
  gets the fix for free (POSIX stat/chmod). Verified: the
  4-scenario grid (755 -> 755 with the content intact, 644 ->
  644, a new file -> the umask default, 600 -> 600), smoke
  7/7, the four gates.
  Runtime-verified by the maintainer; merged to master (1b9d0ce).

- 2026-12-01 — del_line() no longer deletes the [EOF] marker
  (the maintainer's DOS report: insert lines with RETURN, delete
  them with ^Y - the marker could be deleted). NOT a DOS bug:
  the platform-independent del_line regression from the 2026-11-22
  empty-buffer round - with the marker now trailing the last line
  INLINE, the last line has no newline before the marker, the
  old unbounded hunt (while (*gap_end++ != '\n')) ran THROUGH
  the marker into the padding, and the clamp then made the
  marker part of the deletion (the undo save included it; a
  later ^U restored it AS TEXT). The 1995 model was safe by
  construction: the marker on its own row made gap_end ==
  txt_end at BOL and the guard refused - the smoke tests never
  caught it because they always type a trailing RETURN (the
  protected shape). Fix: the hunt is bounded by txt_end and the
  newline eaten only when found - the marker can never enter
  the deletion range. The DOS attribution corrected: the
  dosspeed display branches were audited against the 1995
  original (which ran the hardware ops PLUS corrective
  repaints) - dtoeos's DOS branch had revived the 1995's
  vestigial +1 row (harmless in 1995 only because of the
  repaint) - fixed to the cursor's own row, op only, no
  repaint (the shift IS the update); the dscrlup/dscrldn/
  dinsln branches are correct as-is. Verified: ^Y on the
  inline-marker line (the display keeps [EOF]; ^U restores 3
  bytes WITHOUT the marker - the bug gave 8), the normal-line
  ^Y unchanged (the newline still eaten), the marker-line ^Y
  refusal; smoke 7/7, the DOS build, the four gates.
  Runtime-verified by the maintainer (the 386/MS-DOS pass);
  merged to master (d0525c3).

- 2026-12-01 — The DOS build re-enables the hardware line-ops
  (the 386 sluggishness discussion): the 2026-11-24 desync fix
  disabled winsertln/wdeleteln GLOBALLY, but the desync was an
  NCURSES doupdate bug - PDCurses' DOS backend writes video RAM
  directly and its hardware line ops are a reliable VGA memmove.
  On a 16-25 MHz 386 every scroll/insert/delete repainted the
  affected region cell-by-cell (~20-80 ms) where the VGA shift
  costs ~1-2 ms - VDE-class speed comes exactly from not paying
  that. Fix: the four display() cases (dtoeos/dinsln/dscrlup/
  dscrldn) take #ifdef DOS branches - the wdeleteln/winsertln
  hardware ops on DOS, the virtual-screen repaints everywhere
  else (the desync fix stands; the platform-trio guard keeps it
  rule-compliant). dinsln's DOS branch: winsertln FIRST (the
  shift), then the two-row paint (the line above + the new
  line) - the tail repaint drops out. The proposed display()
  early-out was ANALYZED AND DROPPED: the curs_set(0)/(1) pair
  cannot be skipped on the common paths (the mid-write cursor
  travel it prevents applies to the status/ruler cells too -
  the flicker round's own lesson), and skipping the doupdate
  would strand the terminal cursor on the prompt line after
  every menu. The -3/-s DOS flags re-trial stays pending (the
  original hang was the clib getopt bug, since fixed - the
  flags were never retried after the real fix). Verified: the
  DOS build links (wmake, ts.exe), the cc/gcc-16/mingw gates +
  smoke 7/7 (the UNIX paths byte-identical - the #else bodies
  untouched). The speed verdict + the visual scroll = the
  maintainer's DOSBox/386 pass.

- 2026-12-01 — The [EOF] marker draws in bold (the maintainer's
  readability request: it should not look like written text):
  the new EOF_VIDEO (A_BOLD) video define in ts.h, forced in
  dsp_line's paint loop whenever the byte is at/after txt_end.
  Both marker shapes covered by the one condition (the inline
  "abc[EOF]" trail and the marker on its own row); no block-
  highlight conflict (blk_clamp bounds the block to
  txt_end - 1) and no cntlflag interaction (the marker's bytes
  are printable, never @-rendered). Verified: the raw pty
  bold-scan on both shapes - [EOF] is the only bold segment in
  the edit area, the text stays plain; smoke 7/7, the four
  gates.
  Runtime-verified by the maintainer; merged to master (cae3dc9).

- 2026-12-01 — find() compares in place (the performance review's
  findings): the per-candidate copy+strtoup+strcmp three-pass
  became a single in-place loop that aborts at the first
  mismatching byte (the search string is uppercased ONCE into
  sup up front, the text bytes are uppercased individually and
  never modified), and the first-char prefilter uses sup[0]
  instead of recomputing toupper(*sptr) per scanned byte. The
  asymptotics stay O(n*m) - right for the editor's sizes;
  Boyer-Moore was rejected as over-engineering. The buffers
  fbuf[70]/sup[60] retire with the copy (the sizing was
  verified safe while reviewing: s_str[60] caps the search at
  59 bytes). Verified: the 3-scenario differential vs master's
  binary (the replace-all "foo/Foo/FOo/fOo" -> "bar bar bar
  bar", the Y/N skip/change mix -> "foo bar FOo bar", the
  not-found pass - byte-identical files AND byte-identical
  vt.py screen replays via the same-named spawn copy), smoke
  7/7, the four gates.
  Runtime-verified by the maintainer; merged to master (734521e).

- 2026-11-30 — ULTRIX links against cursesX with two shims (the
  maintainer's report from the ULTRIX hardware: the Makefile
  linked -lncurses everywhere, and -lcursesX then left ungetch
  and curs_set undefined - cursesX.a does not IMPLEMENT them;
  the ts.h prototypes made the COMPILE pass since the DEL-key/
  flicker rounds, but prototypes create no symbols). Fix 1: the
  Makefile's ULTRIX block sets LFLAGS = -lcursesX (the override
  point still wins). Fix 2: display.c carries local ULTRIX
  shims - ungetch() pushes onto a LIFO stack that wait_key()
  serves first (key_scan's ESC-sequence peek is the only
  producer, k_key's first wait_key the only consumer - no other
  reader can race the pushback; the bytes are already keypad-
  translated), and curs_set() is a documented no-op (DEC's
  curses has no cursor-visibility control - the same limitation
  class as terminals without civis; the callers ignore the
  return). The termcap vi/ve implementation was considered and
  SHELVED (the ULTRIX flicker was never reported; ~30 lines of
  untested tputs surface for an absent symptom) - a contained
  follow-up if the flicker shows on the maintainer's VT.
  Verified: a stub-cursesX.h syntax gate on macOS (a minimal
  DEC-shaped header - the has-list, the types, the macros,
  stdio pulled in, COLS/LINES, getyx - lets all five sources
  compile clean under -DULTRIX with the strict flags; the
  first stub attempt via ncurses's header failed on the macro
  clashes, which is what a REAL DEC header avoids); the four
  gates + smoke 7/7 on the normal paths. The link itself is
  the maintainer's hardware pass.
  Runtime-verified by the maintainer (built and ran on real
  ULTRIX); merged to master (ad0c80d).

- 2026-11-30 — The help screens redesigned (the maintainer's
  texts, authored in /Users/egon/Nextcloud as main/q/k/o.txt,
  12 rows each, hand-aligned for 80 columns): the editable
  sources now live IN THE TREE (docs/help/*.txt, with the
  backquote bold markup added to the command keys - ^X/^Qx/^Kx/
  ^Ox/BS,DEL/^^ - and the K/Q/O info line plain, per the
  maintainer) and a portable generator (docs/help/regen.sh, sh +
  POSIX awk, idempotent) splices them into display.c's marked
  region. The maintainer edits the .txt, runs the script, builds
  - no C-string editing. Machinery: HWIDTH (78) retired, the
  per-line [bracket] centering gone (the hand alignment IS the
  design) - help_line paints each row as-is at the fixed
  HELPWIDTH (80) block origin, centered horizontally; do_help
  selects one of four static char * tables and paints them with
  a HELP_ROWS (12) loop (NULL rows allowed). HELP_PROMPT_ROW 13
  (screen row 16): content, one blank row, the prompt - the
  same shared row for the help tables and the ^K-I info screen.
  The screens' content rows end at row 13/14 (screen), the
  prompt at 16. The runtime file-reading alternative was
  rejected (DOS/ULTRIX ship one binary; no build-time tool
  dependencies - the ULTRIX make stands). -Wcomment lesson: the
  glob "*.txt" inside a block comment is "/**" - say "the
  docs/help text files". Verified: the 5-screen vt.py grid
  (the content at rows 3-13/14, row 15 blank, the prompt on 16
  for all five including ^K-I, the rows below blank on a
  30-line file), the bold scope via the raw SGR bytes (the 20
  keys bold, the K/Q/O line plain), smoke 7/7, the four gates.
  Follow-up (the same round): the ^J menu's prompt unified to
  "Press any key" like the sub-help screens - the main screen's
  "For further help" line already names the options; the wording
  round's "Press a MENU key..." phrasing retired before the
  round's merge.
  Runtime-verified by the maintainer; merged to master (3131f8b).

- 2026-11-29 — The tab ruler draws in REVERSE video (the
  maintainer's quick feature, uniform: every character in the
  row - dashes, bars, L/R marks, the V - inverts): ruler_paint()
  sets A_REVERSE before the paint and restores A_NORMAL before
  the wnoutrefresh. The blank stretch past the R mark stays
  plain - wclrtoeol fills with the window background, not the
  transient attribute - so the V drawn alone on that stretch
  (the overflow case) inverts against a plain row. A_REVERSE is
  a standard curses attribute macro on all four platforms (no
  ULTRIX prototype gap); the flicker round's change tracking and
  leaveok are untouched. Verified: the raw pty bytes - SGR 0;7
  (reverse) wraps the ruler's V/dash writes, one per repaint
  (initial + each keystroke's V move), the status line's bold
  unchanged; smoke 7/7, the four gates.
  Runtime-verified by the maintainer; merged to master (06f0c8c).

- 2026-11-28 — Help/info overlays hide the text below them (the
  user's report: a full-screen file kept its lower rows visible
  under ^J/^K-I - "it confuses the user"): the overlays painted
  only their own rows, so the edit window's remaining rows kept
  the text. Fix: the timed-overlay path of do_help() werases the
  window before painting, and info_func() werases the edit window
  before its fields - while a help or info screen is up, ONLY the
  help is visible; on close the main loop's display() repaints
  the text (no new close machinery). The persistent-helpwin path
  is untouched (the text beside it is the design). DEBUGGING
  LESSON: the first vt.py grid showed the fix NOT working - the
  editor was RIGHT all along (the pty stream contained the
  erase, ncurses' ED mode 0 "\x1b[J" after a cursor move), the
  REPLAY TOOL was incomplete: vt.py's ED handler implemented
  only mode 2 (erase whole screen) and silently ignored mode 0
  (erase cursor->end); EL mode 1 added too. A minimal ncurses
  repro (paint 22 lines, werase, repaint) isolated the tool vs
  the editor - check the RAW pty bytes before doubting the
  curses calls. Verified: the 3-session grid (the rows below
  the prompt blank on ^J and ^K-I, the text back and the help
  gone after close), smoke 7/7, the four gates.
  Runtime-verified by the maintainer; merged to master (6294886).

- 2026-11-28 — The command reference gained per-command examples
  (the maintainer's "document all commands, provide examples"):
  the | cursor notation ("foo|bar" = the cursor between the o's)
  introduced under Notation, and -> before each result. Every
  editing command's example was VERIFIED byte-exactly in a pty
  before it went in - nine scripted sessions (^T deletes the
  word AND its trailing spaces: "foo| bar baz" -> "foo|baz"; ^A
  lands before the word to the left (C 9 from the line end), ^F
  at the line end when no word follows (C 14); the auto-indent
  RETURN carries the 4-space indent; ^N splits "foobar" to
  "foo"/"bar" with the cursor at the split point; ^Q-Y, ^^
  ("a|bc" -> "aB|c"), ^Y, ^G). The ^B example documents the
  verified reflow at margin 12 - each re-flowed line KEEPS the
  break space at its end (the soft-line convention), stated
  explicitly. The stale "Out of memory!" quote in the memory-
  model text updated to the new wording. Examples for ^Q-I/^Q-S/
  ^Q-D/^O-R/^O-T/^K-N are the prompted-value form (^Q I 42
  RETURN). Landed in the same commit as the N-default change
  (bdbb01e) - the examples were still uncommitted when that
  request arrived; this entry is the round's record.

- 2026-11-28 — The replace prompt shows the N default: "Change
  (Y/N/*)? " becomes "Change (Y/N/*)? N\b" (the maintainer's
  decision - the last parked item of the wording round). RETURN
  was ALREADY grouped with 'N' in replace()'s switch - the N\b
  only DISPLAYS it, like the other Y/N prompts' N\b trick; the
  status line is wiped by status_line() right after the key, so
  the backspace's cursor position is decorative there. A session
  of bare RETURNs changes nothing. Verified: the prompt display
  (vt.py line 1) + the RETURN-skip-all round-trip byte-exact
  (a two-"foo" file, both matches skipped, 9 bytes unchanged),
  smoke 7/7. The wording parking lot is empty.

- 2026-11-28 — The help/info prompts pinned to one row, and the
  strike-any-key wording retired: the "Strike any key: "/"Strike a
  MENU KEY or RETURN: " prompts were placed IMPLICITLY (wp1 prints
  wherever the preceding text left the cursor), so the row was an
  accident of the last table line's width - the full-width space
  filler lines (CQ6/CO6) wrapped the curses cursor and pushed the
  Q/O prompts one row BELOW the K/menu prompts, and the ^K-I info
  screen sat on its own row too (8 field lines) with a 4-space
  indent the others lacked (the user's report, with the five
  screens pasted). Fix: HELP_PROMPT_ROW (ts.h, 8 - 0-based in the
  edit window, the 11th screen row on a standard terminal) and an
  explicit wmove at all five sites (block_hlp/quick_hlp/onscr_hlp,
  info_func, the ^J menu); do_help's trailing waddstr("\n") - the
  width-dependent positioner - removed. Wording per the
  maintainer: "Press any key" (no colon, no indent - it aligns
  with the info screen's "Control characters:" left edge) and
  "Press a MENU key for additional help or RETURN". The info
  prompt stops depending on the field count. Persistent-help
  (helpwin) has no prompts and is unaffected; the alarm-timed
  re-entries repaint at the same fixed row.
  Verified: the 5-session vt.py grid (the prompt on replayed line
  11, column 0, line 10 clean on all screens), smoke 7/7, the
  four gates.
  Runtime-verified by the maintainer; merged to master (48b5a82).

- 2026-11-28 — Message wording standardized: 22 strings in 23 call
  sites re-worded to the "error:"/"warning:" prefix scheme. Errors:
  "error: numeral expected", "error: out of memory", "error: file
  not found", "error: file too big", "error: failed to read from
  file", "error: failed to write to file" (BOTH the open and the
  write failure - the stage distinction is dropped by design),
  "error: failed to rename file", "error: no name given",
  "error: failed to open shell", "error: command too long to
  execute" (the $SHELL variable), "error: command too long" (the
  command build, x2), "error: block range invalid" (both sites),
  "error: internal error", "error: filename too long",
  "error: need right-margin" (the maintainer's wording, replacing
  "Needs right-margin"). Warnings: "warning: unknown key command",
  "warning: can't format text". Unprefixed by decision: "search
  text not found" (clearer for the user without a prefix).
  Confirmations: "File exists:" -> "File exists;" (matches
  abandon()'s semicolon). Status transients: "TextStar
  loading/writing ..." -> "loading/writing file \"...\" ..."
  (the "TextStar" prefix dropped). Startup: "New file" -> "new
  file" - the only non-blocking warning (the warnflag mechanics
  untouched; it fires for a no-name buffer and for an absent named
  file, NOT for a 0-byte loaded file). The mode prompt's "msDos"
  -> "MSDOS" (the info screen already said MSDOS). Every message
  keeps the trailing space. The requirement-vs-failure rule from
  the breform round is superseded by the prefix scheme. Grid
  findings: load is ^K-L (there is no ^K-E case - it beeps
  key_err); ^K-L on an absent file is SILENT by design (load()
  returns 0 without a message - "error: file not found" belongs
  to ^K-R readblk); the spawn itself emits a "loading file"
  transient; "error: no name given" is unreachable by keys
  (save_fname() aborts before save() - defensive only); the
  too-long-name trigger needs >= TXTNAME_SIZE (2049 on macOS)
  characters; prompt_key errors SWALLOW the dismissing key (a
  scripted session needs a sacrificial key after every error).
  Verified: the 7-session pty grid (12 messages byte-exact,
  TERM=vt100n), smoke 7/7, the four gates.
  Runtime-verified by the maintainer; merged to master (30b83c0).

- 2026-11-28 — ^B without a margin beeps "Needs right-margin"; the
  MR indicator moved: the word-processing round (justification,
  centering, the tab expansion, ^O-B/^O-C) was ABANDONED by the
  maintainer's decision - the architecture (the gap buffer + the
  trailing-space soft/hard convention) does not support the
  distributed justification's paragraph detection without soft-
  return bytes (the 7-bit buffer has none free); the wordproc
  branch was deleted with all its work, per the maintainer's
  "forget about the whole feature". Kept from the round's
  discussion: ^B (the 1995 direct key) with rt_marg == 0 now
  beeps "Needs right-margin " in the key_err style (the any-key
  dismissal); margin RELEASE (MRflag) stays a silent no-op - the
  MR status indicator already explains the state. The MR
  indicator moved from column COLS-27 (overlapping the mode
  field's last byte - the user's report) to COLS-19: the status
  reads "INDENT  INS  MR" / "PASTE  OVR  MR", both mar_rel() and
  status_line() updated; the audited status-line fields are all
  disjoint. Known pre-existing edge (not fixed): a filename
  longer than ~49 characters runs into the L/C field.
  Verified: the 3-scenario grid (the no-margin error, the
  with-margin reflow clean + the after-^O-R-0 error, the MR
  layout in the status line), smoke 7/7, gcc-16.
  Runtime-verified by the maintainer; merged to master (9db84fa).
- 2026-11-27 — Saving to a user-entered name confirms before
  overwriting: ^K-S/^K-X/^K-D on a nameless buffer prompted for a
  name and then silently clobbered an existing file (the user's
  report). The distinction is HOW the name came to the editor: a
  name_typed flag (set by name() - the ^K-N command and the save
  prompt share it) asks "File exists; Overwrite (Y/N)?" when the
  file exists; a loaded name (main()/edit_init, which resets the
  flag) and a successfully SAVED name (the flag clears on success,
  rule 3: "like if the user has loaded the file from the start")
  save without asking. A FAILED save leaves the flag set, so the
  next save still asks. The N answer saves nothing and KEEPS the
  name (an earlier design cleared it, which would have undone a
  deliberate ^K-N rename); name_typed stays set, so the next save
  re-asks until Y or a load. The prompt mirrors abandon()'s
  mechanics (the N\b default display, the echoed Y); the existence
  test is stat() as in main() (writeblk()'s O/A/Q block-write
  prompt is untouched - the user confirmed ^K-W already asks).
  Verified: the 8-scenario grid (the N abort byte-unchanged, the Y
  overwrite + the no-re-ask, the loaded-file pass-through, the
  re-ask after N, ^K-X staying open on N, a fresh name silent, the
  ^K-N scenario) 8/8, smoke 7/7, the four gates, ASan/UBSan clean.
  Harness lessons: relative file names in the grid land in the
  repo CWD (stray files - use absolute paths); the pty log is one
  long line, so prompt occurrences count with grep -o | wc -l,
  never grep -c. Runtime-verified by the maintainer; merged to
  master (730aa18).
- 2026-11-27 — Paste mode (^Q-P) and the insert-mode toggle moved to
  ^Q-V: pasting preformatted text into the terminal accumulated
  indentation (every pasted RETURN ran split_line and carried the
  previous line's indent - the user's "line 1 fits, line 3 shifts"
  report). The user's design: ^P KEEPS enter code (the control-code
  insertion - "may come handy"; ^O-D/cntlflag's display layer
  untouched), the paste toggle joins the ^Q menu. paste_mode global
  (default INDENT); split_line guards the indent copy AND the
  after-cursor trim (the remainder keeps its whitespace - the trim
  skip is the part that would have re-mangled a mid-run paste). The
  status line shows INDENT/PASTE right-aligned in an 8-column field
  before INS/OVR (the INS column unmoved), as part of the
  flicker-round change tracking so a toggle repaints. ^V moved from
  key_scan to q_key (bare ^V now unknown - one meaning per key; the
  Ins key aliases stay); the help screens re-packed (^P=enter code
  next to ^U=undo in the ^J screen, the ^Q screen gains the MODE
  subsection with ^Q-V/^Q-P, widths matched to the originals).
  Verified: the 10-scenario grid (the toggles and status strings,
  the indent carry/plain for RETURN and ^N in both modes, the ^P
  BEL regression) 10/10, smoke 7/7, the four gates, the ASan/UBSan
  pass. No bracketed paste (ESC[200~) by design - most current and
  future targets lack it; the manual toggle is period-faithful.
  Runtime-verified by the maintainer; merged to master (0e4a83b).
- 2026-11-26 — The Makefiles stop rebuilding unchanged sources: the
  objects depended on the build DIRECTORY, whose mtime moves whenever
  a file is created in it - that kept re-dating the objects, so
  make recompiled stragglers on every run (the user's report,
  observed on both the standard Makefile and Makefile.mingw;
  Makefile.mingw additionally had "build" in .PHONY, making every
  make rebuild all five objects outright). Verified with make -n
  and the directory-vs-object mtime stat. Fix (the house-portable
  choice, no GNU order-only prerequisites - ULTRIX-era GNU make
  predates them): the objects depend only on sources and headers,
  and each recipe creates the directory lazily (test -d || mkdir
  -p, parallel-safe). "build" left .PHONY in Makefile.mingw; the
  standalone build: rules stay as manual helpers. Makefile.wcc is
  unaffected (wmake semantics; confirmed by the maintainer on
  OpenWatcom). Supersedes the 2026-11-20 "build directory as a
  prerequisite" dependency design. Verified: make twice = the
  second zero compile lines; rm -rf build (and build.mingw) still
  builds; touch src/ts.h rebuilds all five; smoke 7/7; gcc-16 and
  the wcc gates green.
- 2026-11-24 — The repaint scopes resized for the disabled hardware
  line-ops (the invisible-[EOF]-marker bug): the [EOF]-everywhere fix
  disabled the four winsertln/wdeleteln sites but left their repaint
  scopes sized for them - dinsln painted only TWO rows (the line
  above + the new line) and dscrlup/dscrldn painted ONE row, all
  assuming the physical window shift that no longer happens. On a
  mid-file RETURN the rows below the split stayed stale-by-one: the
  [EOF] marker's true row never painted (the user's Pi/Windows
  report - the marker "disappears", restored by the ^O L full
  redraw; the buffer intact, hence the ^Q R/^Q C navigation
  verified). ncurses' doupdate scroll optimization (idlok TRUE)
  masked it on macOS by hardware-scrolling the diff; PDCurses/Windows
  and the Pi console get no such rescue. Fix: dinsln repaints the
  tail below the new line (disp_page(txt_x + 1, scr_xend) - empty
  for the common append case, zero extra traffic) and the scroll
  modes repaint the full window. Platform-independent virtual-screen
  logic. Verification: the vt100n A/B (a vt100 terminfo with csr/ri
  stripped so the optimizer cannot mask - pre-fix the marker row
  stale-blank, post-fix painted), the 7-scenario display grid
  (split/scrolls/append/^O L) 7/7, smoke 7/7, the four gates, the
  ASan/UBSan pass clean. Runtime-verified by the maintainer on the
  Pi and Windows; merged to master (93a286b).
- 2026-11-24 — The [EOF]-everywhere display desync fixed, and the
  merge omission corrected: the root cause was the ncurses hardware
  line-insert/delete (winsertln/wdeleteln with idlok) desyncing the
  physical screen at the marker boundary (backspace-driven line
  removal on a truly-empty buffer) - the fix disables all four
  hardware line-ops (the dtoeos/dinsln/dscrlup/dscrldn cases); the
  affected rows repaint instead. The fix (ea7b065) had been
  committed on the displayfix branch, but the curs_set round checked
  out the OLDER flicker line and the flicker->master merge never
  carried it - master shipped without the fix and the ULTRIX
  rebuild showed the original bug (a merge omission, not a
  regression; the Pi pass had validated the branch, not master).
  displayfix is merged now (83ccca6). The lesson: verify the fix
  commit is an ancestor of master (git merge-base --is-ancestor)
  before declaring a platform pass valid for master. Verified: the
  four gates + smoke 7/7 + the scripted ENTER x40 / Backspace x40
  repro clean on the merged master; the ULTRIX rebuild is the
  user's pass.
- 2026-11-24 — The ^Q jump commands home the column; the inline-
  marker column lie fixed: line_y()'s boundary branch (the gap at
  txt_end - the marker's '[') answered col 1 - the pre-empty-buffer-
  round model (the marker on its own row). Since the marker trails
  the last text line INLINE, the honest column is len + 1: the
  branch now returns column(txt_end) (bounds at txt_end, never
  enters the marker). The lie desynced the rendered cursor from the
  gap on any buffer whose last line has no trailing newline: ^Q C
  jumped the cursor to the beginning of the file, ^Q D showed C 1,
  and the ^G/^T refusals (correct - the gap really is at the
  marker) looked like dead keys. Pure buffer arithmetic, all
  platforms; ULTRIX only surfaced it. The rework (the maintainer's
  call, WordStar-exact): ^Q R = line 1 column 1, ^Q C = last line
  last column, ^Q I = column 1 of the prompted line - the move_x()
  jump lands, then an explicit line_y() pins the column (^Q S/^Q D
  and the arrows keep the documented column preservation). Verified:
  the 16-scenario grid (five ^Q commands x the no-trailing-newline/
  ENTER/multi-line shapes; status line + saved bytes) 16/16, smoke
  7/7, the four gates, the ASan/UBSan pass over the boundary poking.
  Runtime-verified by the maintainer; merged to master (0609490).
- 2026-11-24 — The status-line cursor flicker fixed with a
  curs_set pair: display() wraps its whole update in
  curs_set(0) ... curs_set(1) - the hardware cursor travels to
  every written cell during doupdate() and was briefly visible in
  the status line ("L num") during held-key scrolling (the user's
  Pi report; leaveok cannot prevent the mid-write pass-through).
  The cursor is now invisible during all updates and reappears
  placed at the edit position. curs_set()'s return is ignored:
  terminals without cursor hiding (civis - e.g. the real ADM-3A)
  cannot hide the cursor; there the limitation is hardware.
  Runtime-verified on the Pi by the maintainer: the [EOF] bug and
  the flicker are gone.
- 2026-11-23 — The status/ruler flicker removed (the slow-terminal
  fix): display()'s tail did THREE wrefresh calls per keystroke
  (the status line unconditionally, the ruler on change, the edit
  window), and each wrefresh repositioned the terminal cursor -
  on a slow machine the cursor visibly hopped status line -> ruler
  -> text (the user's flicker report). The fix: leaveok(TRUE) on
  the status and ruler windows (their refreshes never move the
  terminal cursor; the prompt line keeps its cursor - it is an
  editing surface), status_linecol() gained change tracking plus a
  force flag (status_line() forces after status() erased the line -
  otherwise the tracked skip would lose the L/C fragment), the
  inner wrefresh calls became wnoutrefresh, and display()'s tail is
  ONE wnoutrefresh(editwin) + doupdate() - a single physical update
  per keystroke with the cursor placed by the edit window.
  Measured: the identical editing session writes ~18% fewer
  terminal output bytes; the editing results are byte-identical
  (the differential vs master).
- 2026-11-23 — The mingw-w64 Windows build adopted as the fourth
  gate: Makefile.mingw (the user's working draft, standardized to
  the house style - -O2, -Werror, the explicit ts.exe, the
  build.mingw dir rule, clean, no duplicated variables) cross-
  compiles build.mingw/ts.exe from macOS with the PDCurses wincon
  driver. -DDOS is deliberate: on Windows the DOS-guarded code paths
  are the correct ones (COMSPEC, TEMP, MSDOS file mode, backslash
  handling). Fixed the findings the mingw gcc surfaced: do_alloc()'s
  80286 truncation guard compared unsigned int with long - explicit
  casts, the truncation semantics unchanged. The mingw build runs
  after every source change, like the other gates.
- 2026-11-23 — ^T (delete word) never deletes the newline: the old
  loop deleted the character first and checked afterwards, so a word
  at the end of the line took the newline with it (the lines joined).
  The newline is now a stop-BEFORE boundary (the loop tests the
  character under the cursor) - a word at the line end leaves the
  line empty instead of joining the next line (WordStar-verified by
  the user, including the nuance: with the cursor directly before
  the newline and nothing else to delete, ^T deletes the newline
  itself - the empty-line/line-end removal; mid-line with text
  following, ^T is a no-op). The word-plus-trailing-whitespace
  behavior and the punctuation stops are unchanged. Docs:
  reference.txt's ^T entry.
- 2026-11-23 — The queue is deliberately empty: the left-margin
  feature is shelved - lt_marg and its machinery stay in place
  (compile-time fixed, the ruler's L mark live), the auto-indent
  covers the practical need, and no use case is pressing; a future
  implementation would only add setters plus the ruler's change
  tracking, as the code notes already state. The three parked
  review-round deferrals are closed as accepted-state decisions:
  the unbounded vsprintf (a documented constraint for new call
  sites, nothing reachable today), the signal-handler design (the
  1995 crash-save philosophy with the pointer sanity check, kept),
  and the TSsaved name race (theoretical). Nothing is planned.
- 2026-11-23 — The adm3a terminfo hijacks ^H/^J/^K/^L as the arrow
  keys, and that is accepted: the adm3a terminfo defines
  kcub1=^H, kcud1=^J, kcuf1=^L, kcuu1=^K (the ADM-3A's arrows sent
  exactly those control bytes - vi's hjkl exists for the same
  reason), so curses' keypad() translation (keypad TRUE) turns the
  four bytes into KEY_LEFT/DOWN/RIGHT/UP before key_scan runs - on
  adm3a, delete-left (^H), help (^J), the block menu (^K) and
  repeat-find (^L) are unreachable as control commands. The user
  asked why WordStar under CP/M handled ^J on the same terminal:
  CP/M has no interpretation layer - the BDOS delivers raw bytes,
  WordStar's command table IS the keyboard - while the UNIX terminfo
  resolves the byte's ambiguity (the LF key and the down arrow send
  the SAME byte) toward the arrow. The diamond ^E/^X/^S/^D is
  unaffected (the letters via Ctrl, not intercepted) and the ESC
  substitute covers the block menu; the help is the one real gap on
  adm3a. Documented in reference.txt; rejected: the keypad-off
  input refactor (the editor's own sequence table, the CP/M-faithful
  model) - possible future work if the ADM-3A fidelity matters.
- 2026-11-23 — The DEL key works on terminfos without the
  delete-char capability: on ULTRIX (a vt100-class terminfo without
  kdch1) the DEL key's ESC [ 3 ~ arrived untranslated - the ESC
  opened the ^K-substitute menu ("ESC-" + "Unknown command" flashed,
  per the user), the tail fell through to the text (a '~' typed).
  key_scan's ESC case now peeks non-blocking (nodelay): ESC [ 3 ~ ->
  del_left(); anything else is ungetch'ed back (LIFO, skipping ERR)
  and the menu runs exactly as before - a lone ESC peeks ERR and
  opens the menu with no added latency. No ULTRIX ifdef: every
  kdch1-less terminfo benefits. ts.h gained the ULTRIX prototypes
  for nodelay/ungetch (the known one-line pattern). Verified: the
  TERM=vt100 pty reproduction (the raw sequence now deletes left;
  master typed the '~'), the fast ESC-S save and the lone-ESC menu
  regressions, ASan clean, the four gates + smoke 7/7. The ULTRIX
  hardware pass is the final word.
- 2026-11-22 — load() no longer misreads "no line endings" as Unix:
  the ending detection applied its verdict unconditionally, so
  loading a 0-byte or terminator-less file overwrote the platform
  default - on DOS (default MSDOS) that made every subsequent save
  write 0x0A without the CR (found in the user's DOS runtime pass:
  open an empty file, type test + RETURN, save -> "test\n" instead
  of "test\r\n"; with a fresh name or with -d it was correct, hence
  "sometimes"). load() now tracks whether any '\r'/'\n' was actually
  seen and only applies the detection then - a file with no endings
  keeps the current mode. Files WITH endings are still detected and
  preserved (the documented "loaded files keep their detected
  endings" design; -d/^K F force a mode when wanted).
- 2026-11-22 — The atomic save is UNIX-only: the "<name>.ts<pid>"
  temp name is not a legal FAT 8.3 filename - on DOS fopen() failed
  and every save reported "Can't write to file!" (found in the
  user's DOS runtime pass, the verification we had deferred). DOS
  writes to the destination directly again (the pre-review
  behavior); UNIX keeps the temp+rename atomicity. A FAT-safe temp
  name (extension replaced by ".$$$", stem truncated to 8) is a
  possible future item if DOS save protection is wanted.
- 2026-11-22 — Block markers clamped into the user's text: the
  block range is [blk_beg..blk_end] inclusive and the state machine
  let the markers point at the buffer furniture - ^K B on the
  [EOF] line marked the marker's own byte (the copy then inserted a
  '[': the "[EOF] duplicated" the user saw), and with a stale
  blk_end the copy's ins_size went NEGATIVE into an unsigned - the
  space check passed and the memcpy ran with a ~4 GB size (the
  cursor "behind the [EOF] marker"). The fix: blk_clamp() (a static
  helper) clamps blk_beg >= txt_beg + 1 and blk_end <= txt_end - 1
  and rejects an empty/inverted range with "Block error"; it runs at
  the entry of the copy/move and delete cases; ^K B clamps its mark
  the same way (a cursor on the [EOF] line marks the last text
  byte). Verified: the reproduction (mark at the marker line + copy/
  move + backspaces - no '[' and no "[[EOF]" on screen, the old
  code corrupted), an ASan edge-hammering block session (0
  findings), the four gates + smoke 7/7.
- 2026-11-22 — ^G may delete the newline before the [EOF] marker:
  the doorstep protection was a leftover of the old "marker on its
  own line" invariant, abandoned in the empty-buffer round (the
  resulting state is byte-identical to typing without a trailing
  RETURN, and backspace could already delete it - an asymmetry).
  del_right() now refuses only at txt_end (the marker itself is
  undeletable); reform() KEEPS its join protection - the reflow is
  automatic and must not eat a trailing newline the user typed with
  RETURN, while ^G is an explicit action.
- 2026-11-22 — ^G refusal no longer leaves a phantom undo entry:
  key_scan's ^G did undel_save() BEFORE del_right(), so a refused
  ^G (end of text, or the newline before the [EOF] marker) left a
  phantom undo entry - the next ^U "restored" the never-deleted
  character at the cursor (the extra-newline effect). The refusal
  conditions now mirror del_right()'s and are checked before the
  save; a refused ^G stays a silent no-op. Found while bisecting
  the empty-buffer round's differential tests.
- 2026-11-22 — External-review round (branch "review"): fixes from
  an independent source review, triaged against our own audit.
  - undel() keeps its undo entry when text_ins() fails (no gap
    space) instead of destroying it - the text is no longer lost;
    undo_clear() added (a free-only drain) and used by edit_init()
    and edit_exit() (the old "while (undel());" replayed the
    deletions into a buffer about to be rebuilt).
  - save(): fclose() is called unconditionally (the old
    "ferror(...) || fclose(...)" short-circuit leaked the FILE* on
    every write error), and overwrite saves are ATOMIC: the text
    goes to "<name>.ts<pid>" and is renamed over the destination
    only after a clean close (DOS: remove() first, its rename
    refuses to replace) - a disk-full mid-write leaves the original
    untouched. Appends write directly.
  - find(): candidates bounded by the user's text (txt_end -
    txt_ptr >= s_strlen) - the old unchecked strncpy could read
    ~30 bytes past the allocation on a not-found search reaching
    the tail, and matches could hit the [EOF] marker/padding.
  - load(): ferror() checked after the read loop; a read error
    keeps nothing of the partial load ("Error reading file!").
  - do_shell(): the command build checks the REAL needed length
    (the old check forgot " -c " and the quotes - a 6-byte
    worst-case overflow), double quotes in the command are
    escaped (shell_escape), and the ">" import is stripped from
    respptr before the build (the old commands[] surgery broke on
    escaped tails).
  - do_alloc(): rejects a negative/overflowing allocsize before
    the arithmetic (a corrupt stat size).
  Deferred by decision: the vsprintf hardening (a documented C89
  trade-off, no unbounded external input reaches the formats), the
  signal-handler redesign (the 1995 crash-save philosophy, the gap
  pointers are sanity-checked), the TSsaved name race (theoretical).
  Verified: the differential sessions vs master stay byte-identical
  for the loaded-file paths, the ASan pass over the find-to-the-end
  OOB path + the atomic save + the exit drain (0 findings), the
  atomic saves leave no temp files, the four gates + smoke 7/7.
- 2026-11-22 — Audit round (branch "audit"): text_move() rewritten
  from the per-byte shift loop to one memmove() per direction with a
  memchr()-based newline count (count_lf) and one-shot block-marker
  fixups (jumpmark_fwd/jumpmark_bwd) - byte-identical results
  (differential sessions vs master: cursor moves, block ops with
  marker jumps, reform, find/replace, deletions+undo all identical;
  the backward move is INCLUSIVE of txt_ptr - that inclusiveness is
  how ^S steps one char). load()/save() now read/write in 2K chunks
  with in-memory translation instead of fgetc/fputc per byte.
  undel_save() no longer leaks the node when the text malloc fails;
  edit_exit() frees leftover undo entries (a free-only walk - undel()
  would re-insert). END/^Q D use INT_MAX instead of a 9999-column
  cap (a 10000-char line's END now lands at the true end); ^Q Y's
  scan checks the txt_end bound before dereferencing.
- 2026-11-22 — New files start truly empty: edit_init() no longer
  prepends a newline to a new buffer (the "*--gap_end = '\n'"
  branch). The user-visible blank line 1 WAS that byte; a new file
  now shows the [EOF] marker alone on the first edit row and an
  untouched save writes 0 bytes (the save range is empty by
  save_fname()'s phony-block bounds). Consequence (accepted): a
  file ends with a newline only when RETURN was typed at its end -
  typed text without a trailing RETURN saves without one, and the
  marker trails the last line INLINE ("abc[EOF]"); pressing
  RETURN puts the marker back on its own row. This is consistent
  with the rest of the editor: load() never fabricates newlines
  (newline-less files round-trip byte-perfect) and the marker-line
  path always behaved that way. NOT part of the text: the sentinel
  newline at txt_beg (do_alloc) - save_fname() skips it
  (blk_beg = txt_beg + 1), backward scans stop on it. Invariants
  that remain: the marker is undeletable (del_right refuses at
  txt_end), the newline directly before it is protected
  (del_right/reform), the cursor clamps at the marker start. A
  loaded 0-byte file IS loaded: the "New file" warning (meaning
  "nothing was read from disk") is suppressed for it - edit_init
  tracks a loaded flag from load()'s return. Verified: the byte
  matrix (0/3/4/7/8-byte saves, CRLF),
  the round-trips (0-byte, 1-byte, newline-less), ^G/backspace
  refusals, ^B on newline-less text, ^N/auto-indent, ASan-clean
  scripted session; smoke 2/3/4 gained a RETURN (their newline-
  translation coverage), smoke 5 expects the 0-byte save, new
  smoke 7 pins "no implicit trailing newline".
- 2026-11-21 — TAB capped on whitespace-only lines + the ruler ends
  at the R mark: on a whitespace-only line (the indent-typing state)
  with a right margin set, TAB jumps only to tab stops strictly
  before the margin (cap = 1 + (rt_marg - 2) / tabdef * tabdef); at
  the last such stop TAB is a no-op (nothing inserted) - the indent
  can never reach or cross the margin, leaving room for text. The
  ruler draws no tab stops past the R mark and ENDS at the R mark
  (blank beyond - also blank when scrolled fully past the margin).
  Later still: the V is exempt from the extent - the cursor
  indicator is ALWAYS drawn when the cursor is within the visible
  columns, alone on the blank stretch past the R mark when the
  cursor is beyond it (an overflowed word must not cost the user
  the guide).
  Together with the earlier discussion: the tab/margin overshoot
  cannot arise from indent-typing any more; unbreakable words still
  overflow by design.
  Later the same day the cap was GENERALIZED (the whitespace-only
  scoping was the mistake): a TAB press never lands past the right
  margin, on any line - with a margin set and the cursor at or left
  of it (txt_y <= rt_marg), TAB lands only on a stop <= cap or is a
  no-op; past the margin tabs behave normally (the overflow region's
  escape hatch). ^P-typed literal tabs get the same cap. Loaded
  files' tab bytes still display at their full stops (the rule
  governs where a TAB press lands, not how bytes render). The
  whitespace-only walk (and its gap-jump off-by-one) was deleted -
  the cap needs no line-content test.
- 2026-11-21 — Margin marks in the ruler (WordStar 4 style): 'L' at
  the left margin, 'R' at the right margin (only when set). The
  left margin is now a variable (int lt_marg, from the #define
  LTMARG 1, compile-time fixed - the future left-margin feature
  only adds setters; when it becomes runtime-settable, its setter
  must add it to ruler_paint()'s change tracking). The mark
  precedence in the ruler: V > R > L > | > '-'. The status line's
  position fragment is back to "L n C n" - the RM display there
  was removed again (the ruler's R mark shows the margin live;
  ^K I keeps the numeric fallback).
- 2026-11-21 — ^N is auto-indented like RETURN: the split logic moved
  into the shared split_line (keep_cursor) helper (funcs.c) - the
  scan, the all-or-nothing space check, the newline, the indent copy
  and the bounded trim; RETURN passes keep_cursor = 0 (the cursor to
  the new line, dinsln repaint), ^N passes 1 (the cursor stays at
  the split point - the end of the line above; the gap steps back
  over the indent + the newline, dpage repaint).
- 2026-11-21 — Auto-indent on RETURN: the new line
  starts at the same column as the current one - the leading
  whitespace run (spaces/tabs, byte-exact) is carried over; when the
  cursor sits inside the run, the after-cursor remainder is trimmed
  (not duplicated). One all-or-nothing gap-space check guards the
  whole split; indent 0 = the old plain split. Found on the way:
  move_y()'s backward branch skipped at the boundary but FELL
  THROUGH to text_move() with the stale txt_ptr - ^S at the
  top/left teleported the cursor to the stale position (caught by
  the auto-indent tests); fixed with an early return.
- 2026-11-21 — HOME = start of line (^Q S), END = end of line
  (^Q D) as direct keys; HOME no longer opens the ^Q menu (the
  "HOME-" prompt variant and the ^J-menu HOME alias are gone, the
  "[ HOME key may be substituted for control-Q ]" help line
  removed). Help bracket lines ([ MENU KEYS ... ]) are centered
  dynamically in do_help() (helper help_line(): bracket lines by
  their true strlen, table lines keep the hand alignment).
- 2026-11-21 — Default tab width is 5 (TABDEF), as WordStar had it;
  -t and ^O T override per session.
- 2026-11-21 — Tab ruler below the status line: the
  top bar is now two lines - the plain status line, then the ruler
  row, WordStar style: a dash in every column, '|' at the first
  column AFTER each tab stop (columns tabdef + 1, 2 * tabdef + 1,
  ... - with tab 8 it starts with 8 dashes, then 7 between bars;
  the bar is never the first character) and a 'V' at the cursor's
  column. No underline - the ruler is plain (the first draft had it
  underlined as the "separator line"; removed). The ruler shows
  the visible columns (scr_ybeg..) so tab stops stay true under
  horizontal scrolling, and repaints only when txt_y/scr_ybeg/tabdef/
  COLS changed. editlines = LINES - helplines - 2 everywhere (the
  edit window starts at row 2; the ^J help overlay - the only live
  help path - lands below the ruler). Found on the way:
  toggle_help() has NO caller and helpwin is never assigned - the
  persistent-help-window paths are dead code (kept, geometry made
  consistent; a future cleanup or key binding is a separate
  decision).
- 2026-11-21 — No right margin by default: rt_marg = 0 means "no
  margin" - the old `if (rt_marg < 2) rt_marg = COLS - 5` fallback in
  main() is gone (a programmer's editor wraps nothing unless asked).
  -s0 and ^O R 0 switch the margin off; -s1/^O R 1 are legal (honest
  value, degenerate wrapping); -s requires a digit string after the
  s (!isdigit rejected - the old value <= 1 check incidentally caught
  -sx, and the first draft of the widened check let "-sx" parse as
  "-s0" and swallow the x). reform() returns at once without a
  margin, add_text()'s word wrap never triggers (rt_marg > 0 guard).
  The status line's position fragment is now "L n C n RM n" (column
  COLS - 56, value padded %-6s), showing "-" when no margin is set.
  File names in the status line are shown unquoted, basename only
  (DOS: the last '/' OR '\\' separates).
- 2026-11-20 — Project renamed SUE -> TextStar; the binary is `ts`
  (classic Unix form: the file with main() is named after the program,
  so sue.c -> ts.c and sue.h -> ts.h). User-visible strings carry the
  new name ("TextStar - a WordStar-style text editor", loading/writing
  status, shell-return prompts); identifiers containing the old name
  swept: suerev -> tsrev, sabort -> ts_abort, suestat -> filestat,
  crash-save prefix SUEsaved. -> TSsaved. (old crash files simply go
  unfound). Historical decisions-log entries keep the old names
  verbatim. Known trade-off: `ts` is also a moreutils utility on
  Linux - BINDIR (/lbin) order decides which one wins.
- 2026-11-20 — Overhaul: converted the entire codebase from K&R C to strict
  C89 (prototypes everywhere) so it builds warning-free with `-Wall -Wpedantic`;
  `-Werror` added to enforce it.
- 2026-11-20 — Fixed latent bugs found during the audit: `status()` counted
  status-line blanks with a `char` (overflow on terminals wider than 127 cols,
  same class of bug in `disp_page()`); `sabort()` `strcat`'d into the `HOME`
  environment string; `tempnam()` replaced (deprecated on macOS).
- 2026-11-20 — Chose "fix call sites with NULL fillers" over `<stdarg.h>` for
  the missing-argument call sites of `stat_print`/`status` — but a full clean
  build proved `xw_printw` and `prompt` *must* be variadic: call sites pass
  `int`/`long` printf-arguments (baud rate, cursor position, tab width, memory
  usage) through them, which a `char *` parameter cannot legally carry under
  prototyped C. Both now use `<stdarg.h>` (C89-standard) + `vsprintf`; the
  three `prompt_st` call sites that substitute an int pre-format their prompt
  string instead.
- 2026-11-20 — Verified: full clean rebuild on macOS produces **zero warnings**
  under `-std=c89 -Wpedantic -Wall -Werror`; smoke tests via `expect`/pty:
  editor starts, renders status line, accepts text, saves it (byte-perfect
  round-trip) and exits cleanly.
- 2026-11-20 — Restructured the project: all sources moved to `src/` (via
  `git mv`), object files and the executable build into `build/`. The Makefile
  uses explicit per-object rules (portable `$<`/`$@`, no GNU-isms) with the
  `build` directory as a prerequisite; `sue` is an alias target so
  `make sue`/`make install` keep working.
- 2026-11-20 — One unified build rule for all platforms: the `macos`, `linux`,
  `linuxstatic`, `svr32`, `svr4`, `aix`, `ultrix`, `linuxd`, `linuxdt` and
  `lint` targets were dropped, together with their code paths (AIX
  termio/ioctl blocks, ULTRIX `cursesX.h`, `SUEV32`/`SYSV`, the dead `xLINUX`
  workaround, the Linux `SIGSYS` hack). No `-DMACOS`/`-DLINUX` defines exist
  anymore; the `#ifdef LINUX` `touchwin` in `do_help()` became unconditional.
- 2026-11-20 — Removed the `DOCOLOR` build flag: color support is always
  compiled in; runtime selection via `has_colors()` and `-b`.
- 2026-11-20 — Reformatted all sources to the maintainer's style (Allman
  braces, always-braced bodies, space between function name and paren
  everywhere, floating `*` in return types, name-glued `*` in declarations).
  Pure formatting: verified token-identical after whitespace/brace
  normalization (only exception: one pair of redundant parentheses removed in
  `load()`), zero-warning rebuild, smoke tests byte-perfect.
- 2026-11-20 — Made single-file helpers `static` and removed them from `sue.h`;
  renamed all functions to lower-case snake_case (key_scan, tpa_err, find_func,
  quit_func, set_file_mode, del_line, insert_newline, ...). Rule: underscore at
  word/abbreviation boundaries, abbreviations kept; `insertline` became
  `insert_newline` (not `insert_line`) because term.h defines terminfo
  capability macros like `insert_line` via <term.h>. Variables and macros
  intentionally untouched.
- 2026-11-20 — Closed out the remaining review findings: find() no longer
  uppercases the search string in place (an uppercased copy is compared),
  del_line() restores the cursor position when its undo-save fails, ^P ^@
  (NUL) is rejected with a beep, and the dinsln redraw at the top screen
  line no longer writes at row -1. Added tests/smoke.sh (expect-based
  round-trip tests) and refreshed README.md.
- 2026-11-20 — Bugfix pass from a full manual code review:
  - textins(): per-direction gap-space bounds (the old check allowed
    overrunning the gap by up to 3 bytes, corrupting text next to the gap);
    the newline counter scans the exclusive range now
  - replace(): space check off-by-one could clobber the cursor char when the
    gap was nearly exactly full
  - status_linecol(): label buffer overflow on files with >= 100000 lines
  - xw_printw(): info-screen buffer sized from txtname (new TXTNAME_SIZE in
    sue.h); a very long filename overflowed the old fixed 2000-byte buffer
  - do_alloc(): allocates the new buffer before freeing the old one - an
    out-of-memory failure no longer leaves dangling gap pointers behind
  - do_shell(): guards the respptr[-1] read on empty shell input
  - case_invert(): re-syncs txt_ptr to gap_end - after backward gap moves
    (e.g. ^Q-S) it pointed into the gap and ^^ inverted a free byte
  - key_scan(): repaint on KEY_RESIZE; unknown key codes > 255 no longer
    reach isprint() out-of-domain or get inserted as text
  - tab width clamped to 1..32 (char arithmetic in line_y()/column())
  - reform(): col_cnt signed; the search-back loop can no longer wrap
  - save(): checks ferror()/fclose() - disk-full no longer reports success
  - usage/getopt unified: no-op -n dropped, usage shows [-bdmstu]
  Verified with an ASan/UBSan build (110000-line file, scripted sessions)
  plus the regular smoke tests.
- 2026-11-20 — Added a DOS build (OpenWatcom `wcc386`/`wlink`, DOS/4GW
  32-bit flat, PDCurses) via Makefile.wcc producing `build.dos/sue.exe`.
  Platform code is guarded with `#ifdef UNIX` / `#ifdef DOS`: POSIX signals
  beyond SIGINT/SIGTERM/SIGSEGV/SIGILL, the alarm-based timed help (DOS
  shows the help screens at once instead), setuid/setgid, the popen import
  branch (on DOS ">" is DOS redirection and passes through), SHELL vs
  COMSPEC and HOME vs TEMP/TMP save dirs. PATH_MAX got an #ifndef fallback,
  the unused <term.h> include was removed, the UNIX build defines -DUNIX,
  and the enum filemodes members became MODE_UNIX/MODE_MSDOS/MODE_MACINTOSH
  because -DUNIX collided with the old UNIX enumerator.
- 2026-11-20 — New files default to the platform's file mode: DOS builds
  save with CRLF (MODE_MSDOS), UNIX builds with LF (MODE_UNIX); -d/-m/-u
  override, and loaded files keep their detected endings (load() preserves
  the style the file already had).
- 2026-11-20 — DOS build: maximum speed optimization for 386 (-oneatx -s -3).
- 2026-11-20 — ULTRIX is back as a build target (build and runtime verified
  by the maintainer on real hardware): the Makefile detects it via uname,
  sets CC = gcc and defines -DULTRIX; sue.h uses DEC's extended curses
  (cursesX.h) there and emulates the extended key codes ULTRIX curses lacks
  (KEY_SLEFT/KEY_SRIGHT/KEY_SUSPEND/KEY_HELP/KEY_SFIND, wechochar). Those
  switch cases stay dead on ULTRIX, exactly like the 1995 original.
- 2026-11-20 — ULTRIX cursesX.h declares almost nothing (initscr/newwin/
  subwin/newpad, longname/erasechar/killchar, wgetch/newterm + macros), so
  sue.h carries the full prototype block for every curses routine SUE calls
  - all standard curses signatures, compatible with the old-style header
  declarations. Round 2: getopt itself is also undeclared on ULTRIX - sue.h
  prototypes it (int getopt (int, char **, char *)). The `ii` might-be-
  uninitialized warning from old gcc's conservative dataflow was fixed with
  an initializer in line_y(). ULTRIX cursesX.h has no color API, so that
  build runs monochrome (like the 1995 original, which built ULTRIX without
  DOCOLOR).
- 2026-11-20 — Removed the DEBUG/TRACE/LOOKBUSY feature flags entirely
  (never enabled, never needed - see conventions); the codebase has zero
  conditional feature code left: the only preprocessor decisions left are
  the platform guards (UNIX/DOS/ULTRIX) and the KEY_RESIZE capability
  check. A stray "sleep (1);" accidentally inserted into o_key()'s switch
  during the LOOKBUSY removal was caught by Watcom's unreachable-code
  warning and removed.
- 2026-11-20 — Runtime verification closed out: the DOS build is confirmed
  working on real DOS and the ULTRIX build compiles and works on real
  ULTRIX hardware (both maintainer-tested); the UNIX build is smoke-tested
  on macOS.
- 2026-11-20 — DOS speed flags reverted: `-3 -s` on top of `-oneatx`
  produced a binary that hung at startup on DOSBox and a real 386
  (maintainer-tested); CFLAGS are back to `-bt=dos4g -mf -dDOS -wx -zq
  -oneatx`. A MARKERS=Y stderr-startup-marker build (Makefile hook +
  #ifdef MARKERS blocks in main()) was added to isolate the hang and
  later removed again once the cause was found (see the option-parser
  entry). Faster startup flags remain a pending idea.
- 2026-11-20 — Option parsing is a built-in parser, not `getopt()`: the
  Watcom clib getopt hangs with an empty command line on DOS (reads past
  `argv[1] = NULL`), and the -s option segfaulted since the session-4
  option-string cleanup dropped a colon from the getopt string. Cluster
  options b/d/m/u; -s/-t take attached values only (`-s78`, `-t8`); the
  first non-option argument is the file. No getopt/optarg/opterr/optind
  reference remains anywhere — sue.h carries no option externs (the
  ULTRIX unistd.h gap is gone for good). MARKERS=Y stderr startup
  markers (the diagnostic build that located the DOS hang) were removed
  again after the fix.
- 2026-11-20 — [EOF] separator protection: del_right() refuses to delete
  the newline that terminates the text and reform() refuses to join it
  away (`gap_end + 1 == txt_end`), so Ctrl-G/^B can no longer merge text
  onto the [EOF] line and corrupt the buffer cascade.
- 2026-11-20 — All file I/O is binary ("rb"/"wb"/"ab"): on DOS the CRLF
  text translation no longer double-converts saves; -d/-m/-u now write
  exact CRLF/CR/LF and load()'s own line-ending detection sees the real
  bytes. Binary mode is a no-op on POSIX, so UNIX/macOS is unchanged.
- 2026-11-20 — Color support removed entirely: the display uses the fixed
  monochrome `*_VIDEO` attributes (A_UNDERLINE/A_BOLD) on every platform -
  what `-b` did is now the only behavior. The has_colors()/start_color()/
  init_pair() block and its `#ifdef ULTRIX` guard are gone (one platform
  ifdef fewer; ULTRIX ran this path already), as are the `bwopt` global and
  the `-b` option (usage is `[-dmstu]`; scripts passing -b get a usage
  error). The STATATTR/FLAGATTR/PROMPTATTR/BLOCKATTR/CNTLATTR globals stay
  as the single display-attribute abstraction (the pristine 0.7i original
  had the same mono fallback via the *_VIDEO defines).
- 2026-11-20 — line_y() clamps the cursor at the [EOF] marker: its
  forward scan loop was the one scan without a txt_end bound, so ^Q D
  (end of line) on the marker line walked the cursor through the marker
  into the sentinel padding and typing then wrote behind [EOF], splitting
  the marker on screen ("A[[EOF]" — the user-reported "[[[[[[EOF]"
  garbage). WordStar semantics kept: ^Q D on the marker line = marker
  start; text typed there appends to the last text line. Smoke test 6
  guards it (screen-stream check — the saved file alone hid the bug).

## Known issues / notes (not yet fixed)

- **DOS saves are not atomic**: the temp+rename protection is
  UNIX-only (the FAT 8.3 filename rules reject the temp name - see
  the decisions log). A disk-full mid-save on DOS can damage the
  original; a FAT-safe temp name is a possible future item.

- **ULTRIX build quirks** (compiles and links with gcc on real ULTRIX
  hardware): the Makefile's ULTRIX block links `-lcursesX` (DEC's
  extended curses; ncurses is not used there). cursesX.h declares
  `wgetch`/`wmove`/etc. but NOT
  `wrefresh`/`wattrset`/`wclrtoeol`/`wnoutrefresh`/`doupdate`/`curs_set`/
  `nodelay`/`ungetch`/`leaveok` — ts.h prototypes them under
  `#ifdef ULTRIX`. cursesX.a additionally does not IMPLEMENT
  `ungetch` and `curs_set` — display.c carries local shim
  definitions (`#ifdef ULTRIX`): a LIFO pushback stack served by
  `wait_key()` (key_scan's ESC-peek is the only producer) and a
  no-op cursor call (the documented no-cursor-hiding limitation).
  It also has no color API (mono
  build) and no `KEY_SLEFT`/`KEY_SRIGHT`/`KEY_SUSPEND`/`KEY_HELP`/
  `KEY_SFIND` codes (emulated, dead cases). More missing declarations
  may surface — same one-line fix pattern. Runtime-verified by the
  maintainer: the DEL key works (xterm and vt100 TERMs, with the
  ESC-sequence peek handling the kdch1-less terminfo).
- `ts_abort()` runs after `endwin()`, so its `beep()`/`prompt_key()` calls operate
  on dead windows (original behavior, intentionally kept).
- `load()` returns lines+1 — only truthiness is used by callers, so this is
  harmless; changing it would need care with the empty-file case.
- `prompt()`/`xw_printw()` format via unbounded `sprintf`/`vsprintf` into
  local buffers — safe with the current internal callers, but new call sites
  must keep format strings and argument types bounded.
- The alarm-based timed help calls curses from signal context — technically
  non-reentrant; works in practice (original design, kept).
- Buffer arithmetic assumes 7-bit text (`c &= 0x7F` on load) — no UTF-8 support.
- The Linux target was updated for strict-C89 feature macros but is only
  build-verified on macOS.
