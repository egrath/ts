# TextStar

A WordStar-style text editor for the terminal.

TextStar was born as **SUE** ("Simple Unix Editor"), written 1992–1995
by Point to Point Communications for the Unix systems of that era
(ULTRIX, AIX, SVR3/4). This fork modernizes the code — strict C89,
maintained warning-free — and carries it to six platforms, from a real
DOS 386 to a real VAX. Added along the way: the tab ruler with margin
marks, HOME/END keys, auto-indent, keystroke macros, and a
terminal-independent I/O layer that makes the display backend a
swappable part. The current version is 0.9.

## Features

- **WordStar keybindings**: the `^E ^X ^S ^D` cursor diamond and the
  `^Q` (quick), `^K` (block/file) and `^O` (onscreen) menus. ESC
  replaces `^K`; the arrow, page and insert keys work wherever their
  control equivalent is listed.
- **Block operations**: mark, move, copy, delete, write to a file,
  read a file in — the block is highlighted while marked.
- **Find and replace** (`^Q F` / `^Q A`) with case-independent search
  and repeat (`^L`).
- **Keystroke macros**: `^Q M` records, `^V` replays once, `^Q E`
  replays N times or with `*` until the end of the text or the first
  error. A replay answers its own prompts; keys typed during a replay
  are discarded, ESC or `^U` stop it.
- **Place markers**: `^K 0`–`9` drops marker n on the character right
  of the cursor, `^Q 0`–`9` jumps back to it. Each marker is anchored
  to its character — it rides every edit and dies when the character
  is deleted.
- **The WordStar 4 tab ruler** under the status line, drawn in
  reverse video: tab stops, `L`/`R` margin marks and a `V` at the
  cursor's column. The status line shows the file name, the L/C
  position, INDENT/PASTE, INS/OVR, MR and REC/PLY.
- **Terminal resize**: the screen follows the terminal's size
  changes on the curses platforms (UNIX terminals, Windows
  consoles) — the windows, the ruler, the status line and the view
  are rebuilt live while you drag. A resize landing during a prompt
  or help screen applies when it closes. Grown past the height the
  buffer was sized at, the rows past the text paint blank; below
  80×24 the help and info overlays are refused with a transient
  message.
- **Auto-indent** on RETURN and `^N` — the leading whitespace is
  carried over byte-exact. Paste mode (`^Q P`) turns it off for
  preformatted text.
- **Word wrap** when a right margin is set (`^O R`; none by default,
  right for source code) and paragraph reformatting with `^B`.
- **Undo** of the last deletions (`^U`, repeatable).
- Literal control codes (`^P`), case invert (`^^`), tabs that never
  land past the right margin.
- **Line-ending fidelity**: LF/CRLF/CR is detected on load and
  preserved on save; new files get the platform's ending; `-d/-m/-u`
  and `^K F` override. Saves are atomic on UNIX — the text goes to a
  temporary file first and replaces the original only after a clean
  write, keeping the destination's file mode.
- **Crash-save**: on a fatal signal the buffer is dumped to
  `TSsaved.<pid>` before the editor dies.
- The **[EOF] end-of-text marker** — drawn bold, never deletable, so
  the buffer's edge is always visible and safe.
- Monochrome by design (attributes only, no color modes). Text is
  7-bit.

## Keyboard shortcuts

Notation: `^K S` means Ctrl-K, then S — inside a menu the case does
not matter. The complete reference, with verified examples, is in
[docs/reference.txt](docs/reference.txt); `^J` shows the help screens
inside the editor.

| Keys | Action |
| --- | --- |
| `^E ^X ^S ^D` or arrows | cursor up / down / left / right |
| `^A` / `^F` | word left / word right |
| `^W` / `^Z` | scroll down / up one line |
| `^R` / `^C` or PgUp / PgDn | page back / forward |
| RETURN | newline (auto-indent) |
| `^N` | line break at the cursor |
| Backspace / Del | delete left |
| `^G` | delete under the cursor |
| `^T` | delete the word to the right (and its trailing spaces) |
| `^Y` | delete the line |
| `^U` | undo the last deletion |
| `^P` | enter the next key as a literal control code |
| `^^` | invert the case of the character under the cursor |
| `^Q S` / `^Q D` or Home / End | start / end of the line |
| `^Q R` / `^Q C` | start / end of the file |
| `^Q I` | go to a line number |
| `^Q Y` | delete to the end of the line |
| `^Q F` / `^Q A` / `^L` | find / change / repeat |
| `^Q V` / `^Q P` | insert mode / paste mode |
| `^Q M` / `^V` / `^Q E` | macro record / replay once / replay N or `*` |
| `^K B` `^K K` `^K H` | mark block begin / end, clear the markers |
| `^K V` `^K C` `^K Y` | move / copy / delete the block |
| `^K W` `^K R` | write the block to a file / read a file in |
| `^K S` / `^K D` / `^K L` | save / save + load / load |
| `^K N` / `^K X` / `^K Q` | set the file name / save + exit / quit |
| `^K F` | file mode: Unix (LF), MSDOS (CRLF), Macintosh (CR) |
| `^K I` / `^K !` | info screen / shell escape |
| `^K 0`–`9` / `^Q 0`–`9` | drop a place marker / jump back to it |
| `^O D` / `^O X` | control-character display / margin release |
| `^O R` / `^O T` / `^O L` | right margin / tab width / repaint |
| `^J` | help |

Command line: `ts [-dmstu] [-s<n>] [-t<n>] [file]` — `-d/-m/-u` force
CRLF/CR/LF line endings, `-s<n>` sets the right margin, `-t<n>` the
tab width (2..32).

## Language and architecture

C — strict C89, maintained warning-free under
`-std=c89 -Wpedantic -Wall -Werror` on two compilers. Ten thematic
modules around a gap-buffer core: the text lives in one allocation
with the cursor sitting in a moving gap. Terminal I/O goes through a
small terminal-independent surface (the `ts_` functions in
`src/ts.h`): `src/io_curses.c` implements it on ncurses/PDCurses and
is the only file that touches curses; `src/io_vms.c` implements it
natively on DEC's Screen Management facility — no curses on VMS.

## Platforms and builds

| Platform | Display backend | Status |
| --- | --- | --- |
| macOS | ncurses | runtime-verified |
| Linux | ncurses | build-verified |
| Windows | PDCurses (wincon) | runtime-verified |
| MS-DOS | PDCurses (DOS/4GW) | runtime-verified on real DOS |
| ULTRIX | DEC's extended cursesX | runtime-verified on real hardware |
| OpenVMS (VAX) | DEC SMG — no curses | runtime-verified on real hardware |
| AmigaOS 2.0+ (V36) | Intuition RastPort — no curses | build-verified (probe next) |

### macOS / Linux (ncurses)

    make

builds `build/ts`. On macOS the editor is smoke-tested; on Linux it
compiles clean but has not been runtime-tested.

### Windows (mingw-w64 cross-build, PDCurses wincon)

    make -f Makefile.mingw

builds `build.mingw/ts.exe`. PDCurses' wincon driver is expected in
`~/opt/pdcurses.mingw` — adjust the paths in the Makefile for your
setup. `-DDOS` is deliberate: on Windows the DOS-guarded code paths
are the correct ones.

### MS-DOS (OpenWatcom, DOS/4GW 32-bit, PDCurses)

    wmake -f Makefile.wcc

builds `build.dos/ts.exe` with OpenWatcom C386 and links PDCurses
for DOS/4GW (expected in `~/opt/pdcurses` — adjust the paths in the
Makefile). Verified on real DOS, on a 386 and in DOSBox.

### ULTRIX (DEC's extended curses)

    make

The Makefile detects ULTRIX via `uname -s`, switches to DEC's
`cursesX` library and to gcc. Needs GNU make on ULTRIX. Verified on
real ULTRIX hardware.

### OpenVMS (VAX — DEC's Screen Management, no curses)

    $ MMS

`DESCRIP.MMS` at the tree root builds `build_vms/ts.exe` with
`CC/OPTIMIZE` (DEC C / Compaq C 6.4, OpenVMS 5.5-2). `$ MMS
[.BUILD_VMS]VMSPROBE.EXE` builds the diagnostic probe; `$ MMS CLEAN`
removes the objects and executables. The whole port is self-contained
— unpack the tree, run MMS: the raw keyboard mode (PASTHRU, no TTSYNC,
Ctrl+T/Y interceptors off) is set up and restored by the program
itself. Text files load through the C RTL's text mode, so RMS record
formats (variable-length, VFC) load with line breaks; saves always
create Stream_LF files (carriage-return carriage control) — a file
loaded in another record format is converted on save.

### AmigaOS 2.0+ (V36 — Intuition on a custom screen, no curses)

    make -f Makefile.amiga

cross-builds `build.amiga/ts` (a hunk executable) with **vbcc** and
the NDK 3.9 headers from the UNIX host; `make -f Makefile.amiga
probe` builds `tests/amigaprobe.c`, the instrument that verifies
the screen, the soft styles, and the keyboard mapping before the
editor runs. `make amigacheck` is the off-hardware gate. The
backend opens its own custom screen (640×256 PAL / 640×200 NTSC,
topaz 8) with one borderless window **and the classic Intuition
menu strip in the screen's drag bar** (Project, Goto, Edit,
Format, Block, Search, Macro — each item injects its `^K-S`-style
key sequence exactly as if typed, and works from prompts and help
screens via a conditional `^U` escape; the Project menu ends with
a separator bar and an **About** requester showing the version
and the project URL); the screen drags by its bar like any
custom-screen application. Text is LF-native, so no
line-ending translation exists at all. Rendering is double-
buffered (one blitter blit per update, the runs collected, the
scrolls hardware-shifted via `ScrollRaster`) — smooth on an
A1200. Launch with a generous stack (`stack 16000` in the Shell).

## Documentation

- [docs/reference.txt](docs/reference.txt) — every command, with
  verified examples.
- `^J` inside the editor — the help screens.
- [AGENTS.md](AGENTS.md) — the project's conventions and its complete
  decisions log, for contributors (humans and agents alike).
