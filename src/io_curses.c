/* #######################################################################
 * io_curses.c - TextStar I/O backend: curses.
 * purpose:
 *     The ONE file in the codebase that knows curses exists. It
 *     implements the terminal-independent ts_ surface declared in
 *     ts.h (windows, attributes, key codes, the input funnel's
 *     primitives) on top of curses - ncurses on UNIX/macOS/Linux,
 *     PDCurses on DOS and Windows, DEC cursesX on ULTRIX.
 * notes:
 *     A backend for a curses-less target is a sibling file
 *     (io_vms.c, io_panos.c, ...) implementing the same ts_ surface;
 *     the Makefile picks one per target. The core never includes
 *     curses.h and never sees a WINDOW, a chtype or a KEY_* code.
 *     The terminal resize: ts_term_resize() re-reads the size and
 *     rebuilds the windows (curses platforms); cursesX has no
 *     KEY_RESIZE - the_winch's SIGWINCH probe synthesizes the
 *     event (the ULTRIX arm; the hardware pass is its gate).
 * ####################################################################### */

#include "ts.h"
#include <curses.h>

#if defined(SIGWINCH)
#include <signal.h>
#include <sys/ioctl.h>
#endif

#ifdef ULTRIX
/* DEC's cursesX.h declares almost nothing: initscr/newwin/subwin/
 * newpad, longname/erasechar/killchar, wgetch/newterm - plus macros.
 * Everything else this backend calls is prototyped here - except
 * ungetch and curs_set, which cursesX.a does not IMPLEMENT either:
 * this file carries shim definitions for both (the pushback stack
 * served by ts_read_key, and the documented no-op cursor call -
 * DEC's curses has no cursor-visibility control). */
extern int beep (void);
extern int clearok (WINDOW *, bool);
extern int delwin (WINDOW *);
extern int endwin (void);
extern int idlok (WINDOW *, int);
extern int keypad (WINDOW *, int);
extern int noecho (void);
extern int nonl (void);
extern int overwrite (WINDOW *, WINDOW *);
extern int doupdate (void);
extern int wnoutrefresh (WINDOW *);
extern int leaveok (WINDOW *, bool);
extern int raw (void);
extern int touchwin (WINDOW *);
extern int waddch (WINDOW *, chtype);
extern int waddstr (WINDOW *, char *);
extern int wattroff (WINDOW *, int);
extern int wattron (WINDOW *, int);
extern int wattrset (WINDOW *, int);
extern int wclrtoeol (WINDOW *);
extern int wdeleteln (WINDOW *);
extern int werase (WINDOW *);
extern int winsertln (WINDOW *);
extern int wmove (WINDOW *, int, int);
extern int wrefresh (WINDOW *);

/* cursesX lacks the extended key codes: the emulated codes are never
 * delivered by the terminal, so the affected switch cases simply
 * stay dead on that platform. */
#ifndef KEY_SLEFT
# define KEY_SLEFT 0770
#endif
#ifndef KEY_SRIGHT
# define KEY_SRIGHT 0771
#endif
#ifndef KEY_SUSPEND
# define KEY_SUSPEND 0776
#endif
#ifndef KEY_HELP
# define KEY_HELP 0772
#endif
#ifndef KEY_SFIND
# define KEY_SFIND 0773
#endif
#ifndef KEY_END
# define KEY_END 0552
#endif
#ifndef KEY_RESIZE
# define KEY_RESIZE 0777		/* cursesX has none: the switch case
					 * compiles dead; the real resize
					 * arrives via the_winch's
					 * synthesized TS_KEY_RESIZE */
#endif
#endif /* ULTRIX */

static WINDOW *wins[TS_WIN_COUNT];

int	TS_COLS = 80;			/* The terminal's width  */
int	TS_LINES = 24;			/*   and height          */

static int the_key (int k);
static chtype the_attrs (unsigned attr);

/* #######################################################################
 * static chtype the_attrs (unsigned attr)
 * purpose:
 *     Map the core's TS_ATTR_* bits onto the curses attribute bits
 *     (the chtype composition for waddch/wattrset).
 * returns:
 *     The curses attribute value.
 * parameters:
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
static chtype the_attrs (unsigned attr)
{
	chtype	a;

	a = 0;
	if (attr & TS_ATTR_BOLD)
	{
		a |= A_BOLD;
	}
	if (attr & TS_ATTR_UL)
	{
		a |= A_UNDERLINE;
	}
	if (attr & TS_ATTR_REV)
	{
		a |= A_REVERSE;
	}
	return (a);
}

#ifdef ULTRIX
/* ============ ULTRIX cursesX shims (ungetch, curs_set) ============ */

static int ustack[8];			/* The ungetch pushback (LIFO) */
static int ucount = 0;

int ungetch (int c)
{
	if (ucount >= 8)
	{
		return (ERR);
	}
	ustack[ucount++] = c;
	return (OK);
}

int curs_set (int mode)
{
	(void) mode;
	return (OK);
}
#endif

#if defined(SIGWINCH)
/* ======== the terminal-resize probe (every SIGWINCH curses) ======== */
/* OUR OWN SIGWINCH handler, displacing the library's own: ncurses
 * 5.4's handler does its resize work IN SIGNAL CONTEXT, and a signal
 * landing mid-doupdate or mid-window-op corrupts the screen state
 * and faults - the maintainer's intermittent SIGBUS during a drag,
 * reproduced at a 2/3 rate at 4 ms cadence, with the fault position
 * deterministic: right after the status line's paint, inside the
 * resize handler's own repaint (the widest in-flight window). The
 * minimal curses programs without an application resize handler
 * survive the same storm, and lldb-supervised runs never fault
 * (ptrace perturbs the signal timing) - the signal-context work is
 * the only reentrancy a single-threaded program has. the_winch is
 * async-safe only: one ioctl and three ints. ALL resize work
 * * happens at the keystroke boundary: the read path synthesizes
 * TS_KEY_RESIZE (siginterrupt makes the blocked wgetch return on
 * the signal) and ts_term_resize() runs resize_term() with the
 * recorded size at the safe point. On ULTRIX the same shape stands
 * in for cursesX's nonexistent KEY_RESIZE; where SIGWINCH does not
 * exist (DOS/PDCurses), the handler is not installed and the
 * library's own KEY_RESIZE keeps working. */
static volatile int	winch_flag = 0;		/* A resize is pending */
static volatile int	winch_rows = 0;		/* The recorded size   */
static volatile int	winch_cols = 0;

static void the_winch (int sig)
{
#ifdef TIOCGWINSZ
	struct winsize	ws;

	if (ioctl (0, TIOCGWINSZ, &ws) == 0 &&
		ws.ws_row > 0 && ws.ws_col > 0)
	{
		winch_rows = ws.ws_row;
		winch_cols = ws.ws_col;
	}
#endif
	(void) sig;
	winch_flag = 1;
}

#if !defined(ULTRIX)
extern int resize_term (int, int);		/* ncurses: bring the library's
						 * screen state to the recorded
						 * size at the safe point (its
						 * own handler is displaced;
						 * C89-compatible redeclare -
						 * the header may guard it) */
#endif
#endif /* SIGWINCH */

/* #######################################################################
 * void ts_term_init (void)
 * purpose:
 *     Bring the terminal up: curses in, the monochrome modes, the
 *     four windows (status, ruler, edit, prompt - the prompt
 *     overlaps the edit window's first row), the extended-key
 *     translation, and the no-flicker cursor contract for the
 *     status and ruler windows.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Reads helplines (the help overlay's height) and writes
 *     editlines and TS_COLS/TS_LINES. The caller checks TS_COLS
 *     against its minimum afterwards.
 * ####################################################################### */
void ts_term_init (void)
{
	initscr ();				/* Initialize 'curses' from environment */

	TS_COLS = COLS;
	TS_LINES = LINES;

	noecho ();				/* Do not echo characters typed at keyboard */
	nonl ();				/* Pass ^M thru to TextStar as-is */
	raw ();

	editlines = TS_LINES - helplines - 2;	/* Status line + ruler on top */

	/* Set up the windows: */
	wins[TS_WIN_STATUS] = newwin (1, COLS, 0, 0);			/* Top line */
	wins[TS_WIN_RULER]  = newwin (1, COLS, 1, 0);			/* Tab ruler */
	wins[TS_WIN_EDIT]   = newwin (editlines, COLS, helplines + 2, 0);	/* Next 2 overlap */
	wins[TS_WIN_PROMPT] = newwin (1, COLS, helplines + 2, 0);
	wins[TS_WIN_HELP]   = (WINDOW *) NULL;	/* Persistent help: not created */

	/* The status and ruler refreshes must not move the terminal
	 * cursor (the flicker fix): leave it where the edit window
	 * puts it. The prompt line is an editing surface and keeps
	 * its cursor. */
	leaveok (wins[TS_WIN_STATUS], TRUE);
	leaveok (wins[TS_WIN_RULER], TRUE);

	keypad (wins[TS_WIN_EDIT], TRUE);	/* Interpret extended keycodes */
	keypad (wins[TS_WIN_PROMPT], TRUE);

#if defined(SIGWINCH)
	signal (SIGWINCH, the_winch);		/* Displace the library's own
						 * handler: its resize work in
						 * signal context is the
						 * SIGBUS class (see the
						 * probe's comment) */
	siginterrupt (SIGWINCH, 1);		/* The blocked read returns on
						 * the resize signal (no
						 * SA_RESTART) - liveness */
#endif
	ts_cursor_visible (1);
}
/* #######################################################################
 * void ts_term_layout (void)
 * purpose:
 *     Recreate the window geometry after the help overlay's height
 *     changed (toggle_help): the edit and prompt windows overlap
 *     differently then, so they are destroyed and recreated; the
 *     status and ruler windows keep their geometry.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Reads helplines, writes editlines. The geometry comes from
 *     TS_COLS/TS_LINES (the backend's current size: init sets them
 *     from curses, ts_term_resize refreshes them), so the call is
 *     correct after a resize too. The keypad translation is
 *     re-applied because newwin() windows start without it.
 * ####################################################################### */
void ts_term_layout (void)
{
	delwin (wins[TS_WIN_EDIT]);
	delwin (wins[TS_WIN_PROMPT]);
	editlines = TS_LINES - helplines - 2;	/* Status line + ruler on top */
	wins[TS_WIN_EDIT]   = newwin (editlines, TS_COLS, helplines + 2, 0);	/* Next 2 overlap */
	wins[TS_WIN_PROMPT] = newwin (1, TS_COLS, helplines + 2, 0);
	keypad (wins[TS_WIN_EDIT], TRUE);	/* Interpret extended keycodes */
	keypad (wins[TS_WIN_PROMPT], TRUE);
}
/* #######################################################################
 * void ts_term_resize (void)
 * purpose:
 *     Follow a terminal resize: re-read the size into TS_COLS/
 *     TS_LINES, recreate the status and ruler windows at the new
 *     width (leaveok re-applied - newwin() windows start without
 *     it) and hand the edit/prompt pair to ts_term_layout(), which
 *     also recomputes editlines and re-applies keypad. The caller
 *     repaints (repaint()) and invalidates the tracked painters
 *     (display_invalidate()) - a height-only resize changes none of
 *     their inputs, and the fresh windows are blank.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     On ncurses the size comes from curses itself (COLS/LINES are
 *     current when KEY_RESIZE is delivered). On ULTRIX cursesX they
 *     are stale after initscr - the_winch's TIOCGWINSZ recording is
 *     the only fresh source. A size below the status line's field
 *     anchors garbles the top rows (accepted: silent, recoverable
 *     by resizing back; the cursor clamps keep it crash-free).
 *     ts_term_resize is a documented no-op on the SMG and Amiga
 *     backends: those screens have no resize events.
 * ####################################################################### */
void ts_term_resize (void)
{
#if defined(ULTRIX)
	/* cursesX: COLS/LINES are stale after initscr - the_winch's
	 * recording is the only fresh source. */
	TS_COLS = winch_cols > 0 ? winch_cols : COLS;
	TS_LINES = winch_rows > 0 ? winch_rows : LINES;
#else
#if defined(SIGWINCH)
	if (winch_rows > 0 && winch_cols > 0)
	{
		/* Our handler displaced the library's own, so its
		 * COLS/LINES are stale: resize_term() with the recorded
		 * size brings the internals and stdscr current - at
		 * this keystroke-boundary safe point, never in signal
		 * context. resizeterm() is NOT used: it also queues a
		 * courtesy KEY_RESIZE into the input stream, which our
		 * handler consumes and re-calls it with - the infinite
		 * resize loop (keys eaten, ~10 KB of clearok repaint
		 * per cycle: the startup hang). resize_term queues
		 * nothing (probe-verified). */
		resize_term (winch_rows, winch_cols);
		TS_COLS = winch_cols;
		TS_LINES = winch_rows;
	}
	else
#endif
	{
		TS_COLS = COLS;
		TS_LINES = LINES;
	}
#endif
	delwin (wins[TS_WIN_STATUS]);
	delwin (wins[TS_WIN_RULER]);
	wins[TS_WIN_STATUS] = newwin (1, TS_COLS, 0, 0);
	wins[TS_WIN_RULER]  = newwin (1, TS_COLS, 1, 0);
	leaveok (wins[TS_WIN_STATUS], TRUE);
	leaveok (wins[TS_WIN_RULER], TRUE);
	ts_term_layout ();			/* Edit/prompt + editlines */

	/* The physical screen is never trusted after a resize: a
	 * SIGWINCH can land mid-doupdate or between the model's
	 * bookkeeping and the write, leaving split-sequence garbage
	 * rendered as text and rows the diff believes are clean
	 * (they aren't) - the lagging-rebuild cycle leaves the
	 * resized screen's fresh area uncovered. clearok(CURSCR,
	 * TRUE) is the canonical garbled-screen repair: doupdate
	 * consults curscr's flag and clears the physical screen,
	 * repainting everything - discarding the stale belief.
	 * (stdscr's flag is inert: nothing wnoutrefreshes stdscr.)
	 * The drag-storm drain bounds the cost to one full repaint
	 * per delivered event. */
	clearok (curscr, TRUE);
}
/* #######################################################################
 * void ts_term_done (void)
 * purpose:
 *     Give the terminal back: curses out. Used by the normal quit
 *     paths and by the error and signal handlers (which run after
 *     this and must not paint).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void ts_term_done (void)
{
	endwin ();
}
/* #######################################################################
 * void ts_term_recover (void)
 * purpose:
 *     Re-enter the backend after the core ran an external process
 *     on the terminal (the shell escape's teardown/spawn/ENTER).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     NO-OP on curses: the endwin/system/refresh shell-out idiom of
 *     the 1995 original relies on curses re-entering itself at the
 *     next refresh - nothing is called between ts_term_done and the
 *     main loop's next flush. The SMG backend has no such implicit
 *     re-entry (ts_term_done deletes its objects), so it
 *     reimplements this as the full ts_term_init; see io_vms.c.
 * ####################################################################### */
void ts_term_recover (void)
{
}
/* #######################################################################
 * void ts_set_cursor (int w, int row, int col)
 * purpose:
 *     Position the cursor in window w (0-based row/col in the
 *     window's own coordinates).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int row, int col: 0-based position.
 * ####################################################################### */
void ts_set_cursor (int w, int row, int col)
{
	wmove (wins[w], row, col);
}
/* #######################################################################
 * void ts_attr_set (int w, unsigned attr)
 * purpose:
 *     Set the window's attribute state: the characters written
 *     afterwards (ts_addch/ts_addstr) wear it.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_attr_set (int w, unsigned attr)
{
	wattrset (wins[w], the_attrs (attr));
}
/* #######################################################################
 * void ts_attr_on (int w, unsigned attr)
 * purpose:
 *     Add attribute bits to the window's state (an OR).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_attr_on (int w, unsigned attr)
{
	wattron (wins[w], the_attrs (attr));
}
/* #######################################################################
 * void ts_attr_off (int w, unsigned attr)
 * purpose:
 *     Remove attribute bits from the window's state.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_attr_off (int w, unsigned attr)
{
	wattroff (wins[w], the_attrs (attr));
}
/* #######################################################################
 * void ts_addch (int w, int ch)
 * purpose:
 *     Write one character into window w at the cursor, wearing the
 *     window's current attribute state (ts_attr_set/on/off).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int ch: the character (0x00-0xFF).
 * ####################################################################### */
void ts_addch (int w, int ch)
{
	waddch (wins[w], (chtype) ch);
}
/* #######################################################################
 * void ts_addstr (int w, char *s)
 * purpose:
 *     Write a string into window w at the cursor, wearing the
 *     window's current attribute state.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     char *s: the text (NUL-terminated).
 * ####################################################################### */
void ts_addstr (int w, char *s)
{
	waddstr (wins[w], s);
}
/* #######################################################################
 * void ts_put_cell (int w, int ch, unsigned attr)
 * purpose:
 *     Write one character with an EXPLICIT attribute, ignoring the
 *     window's state - for the composed per-cell cases (the block
 *     highlight, the bold [EOF] marker, the reverse ruler).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int ch: the character.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_put_cell (int w, int ch, unsigned attr)
{
	waddch (wins[w], (chtype) ch | the_attrs (attr));
}
/* #######################################################################
 * void ts_clrtoeol (int w)
 * purpose:
 *     Clear window w from the cursor to the end of the row (with
 *     the window's background, not the attribute state).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_clrtoeol (int w)
{
	wclrtoeol (wins[w]);
}
/* #######################################################################
 * void ts_erase (int w)
 * purpose:
 *     Clear window w entirely.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_erase (int w)
{
	werase (wins[w]);
}
/* #######################################################################
 * void ts_rule (int w, unsigned attr)
 * purpose:
 *     Draw a horizontal rule across window w's full width at the
 *     cursor's row: the curses backend uses its line-drawing
 *     character, a plain backend would use dashes.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the attribute bits.
 * ####################################################################### */
void ts_rule (int w, unsigned attr)
{
	int	i;

	for (i = 0; i < COLS; i++)
	{
		ts_put_cell (w, ACS_HLINE, attr);
	}
}
/* #######################################################################
 * void ts_copy_bg (void)
 * purpose:
 *     Copy the edit window's background under the prompt line
 *     (curses quirk workaround: affects the next overwrite only).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void ts_copy_bg (void)
{
	overwrite (wins[TS_WIN_EDIT], wins[TS_WIN_PROMPT]);
}
/* #######################################################################
 * void ts_touch (int w)
 * purpose:
 *     Mark window w as wholly changed so the next flush repaints
 *     every cell (curses quirk workaround; needed for DEC).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_touch (int w)
{
	touchwin (wins[w]);
}
/* #######################################################################
 * void ts_update (int w)
 * purpose:
 *     Window w's changes are queued for the physical screen but the
 *     cursor is not moved yet (the flicker architecture: several
 *     ts_update calls, then ONE ts_flush).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_update (int w)
{
	wnoutrefresh (wins[w]);
}
/* #######################################################################
 * void ts_flush (void)
 * purpose:
 *     One physical update for everything queued: cell diffs are
 *     written and the terminal cursor ends at the last-updated
 *     window's cursor position.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void ts_flush (void)
{
	doupdate ();
}
/* #######################################################################
 * void ts_refresh (int w)
 * purpose:
 *     Update window w and flush immediately - the cursor travels
 *     to this window (the callers know and accept it).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_refresh (int w)
{
	wrefresh (wins[w]);
}
/* #######################################################################
 * void ts_scroll_ok (int w, int on)
 * purpose:
 *     Permit or forbid hardware scrolling / the hardware line ops
 *     for window w. The core toggles this around the incremental
 *     repaints (an old curses bug makes the hardware codes bad on
 *     full pages).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int on: 1 = permitted, 0 = forbidden.
 * ####################################################################### */
void ts_scroll_ok (int w, int on)
{
	idlok (wins[w], on);
}
/* #######################################################################
 * void ts_delete_line (int w)
 * purpose:
 *     The hardware line operation: delete the cursor's row in
 *     window w, the rows below shift up. Only used on the DOS
 *     backend paths (PDCurses' VGA memmove); ncurses' variant
 *     desyncs the display at the marker boundary.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_delete_line (int w)
{
	wdeleteln (wins[w]);
}
/* #######################################################################
 * void ts_insert_line (int w)
 * purpose:
 *     The hardware line operation: insert a blank row at the
 *     cursor's row in window w, the rows below shift down. DOS
 *     paths only, like ts_delete_line.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_insert_line (int w)
{
	winsertln (wins[w]);
}
/* #######################################################################
 * int ts_read_key (int w)
 * purpose:
 *     Read one key: blocking; the extended codes are translated to
 *     TS_KEY_*, 0x00-0xFF pass through as characters. Reading
 *     refreshes w if it is changed (the curses contract).
 * returns:
 *     The key code (a character or a TS_KEY_*).
 * parameters:
 *     int w: the ts_win window (its refresh is the point).
 * notes:
 *     On ULTRIX the ungetch pushback stack is served first.
 * ####################################################################### */
int ts_read_key (int w)
{
	int	k;
	int	retries = 0;			/* The interrupted-read bound */

#if defined(SIGWINCH)
	if (winch_flag)			/* A resize landed during the */
	{				/* last read: report it once */
		winch_flag = 0;
		return (TS_KEY_RESIZE);
	}
#endif
#ifdef ULTRIX
	if (ucount > 0)
	{
		return (ustack[--ucount]);
	}
#endif
	k = wgetch (wins[w]);
	while (k == ERR)
	{
#if defined(SIGWINCH)
		if (winch_flag)
		{
			/* The read was interrupted by our SIGWINCH (no
			 * SA_RESTART) and the library reports ERR: the
			 * event is the resize itself. */
			winch_flag = 0;
			return (TS_KEY_RESIZE);
		}
#endif
		/* A plain ERR is an interrupted read, not a key event:
		 * returning it as -1 would leak the queued real key to
		 * the NEXT read (the F-dance lesson: the help dismissed
		 * itself on -1 and the user's RETURN hit key_scan as
		 * typed text). Retry, bounded against a dead terminal. */
		retries++;
		if (retries > 3)
		{
			return (-1);
		}
		k = wgetch (wins[w]);
	}
	return (the_key (k));
}
/* #######################################################################
 * int ts_peek_key (void)
 * purpose:
 *     Non-blocking look at the input queue: the next key if one is
 *     waiting, -1 if the queue is empty. Does not disturb the
 *     cursor.
 * returns:
 *     The key code, or -1.
 * parameters:
 *     None.
 * notes:
 *     On ULTRIX the ungetch pushback stack is served first.
 * ####################################################################### */
int ts_peek_key (void)
{
	int	k;

#if defined(SIGWINCH)
	if (winch_flag)			/* A pending resize is the */
	{				/* next event (consumed) */
		winch_flag = 0;
		return (TS_KEY_RESIZE);
	}
#endif
#ifdef ULTRIX
	if (ucount > 0)
	{
		return (ustack[--ucount]);
	}
#endif
	nodelay (wins[TS_WIN_EDIT], TRUE);
	k = wgetch (wins[TS_WIN_EDIT]);
	nodelay (wins[TS_WIN_EDIT], FALSE);
	if (k == ERR)
	{
#if defined(SIGWINCH)
		if (winch_flag)		/* Interrupted mid-scan by the */
		{			/* resize: report it once */
			winch_flag = 0;
			return (TS_KEY_RESIZE);
		}
#endif
		return (-1);
	}
	return (the_key (k));
}
/* #######################################################################
 * void ts_unread_key (int k)
 * purpose:
 *     Push one key code back: the next ts_read_key/ts_peek_key
 *     delivers it again.
 * returns:
 *     Nothing.
 * parameters:
 *     int k: the key code.
 * ####################################################################### */
void ts_unread_key (int k)
{
	ungetch (k);
}
/* #######################################################################
 * void ts_beep (void)
 * purpose:
 *     Audio bell.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void ts_beep (void)
{
	beep ();
}
/* #######################################################################
 * void ts_cursor_visible (int on)
 * purpose:
 *     The terminal cursor's visibility. Terminals without cursor
 *     hiding (civis) cannot hide it: the call is ignored there
 *     (a hardware limitation).
 * returns:
 *     Nothing.
 * parameters:
 *     int on: 1 = visible, 0 = hidden.
 * ####################################################################### */
void ts_cursor_visible (int on)
{
	curs_set (on);
}
/* #######################################################################
 * char * ts_term_name (void)
 * purpose:
 *     The terminal description's verbose name (for the info screen
 *     and the startup error message).
 * returns:
 *     A static string from the backend (do not free).
 * parameters:
 *     None.
 * ####################################################################### */
char * ts_term_name (void)
{
	return (longname ());
}
/* #######################################################################
 * static int the_key (int k)
 * purpose:
 *     Translate a backend key code into the core's TS_KEY_*
 *     vocabulary; 0x00-0xFF pass through as literal characters.
 * returns:
 *     The TS_KEY_* code or the literal character.
 * parameters:
 *     int k: the backend key code.
 * notes:
 *     -1 (nothing waiting) passes through as -1.
 * ####################################################################### */
static int the_key (int k)
{
	switch (k)
	{
	case KEY_DOWN:		return (TS_KEY_DOWN);
	case KEY_UP:		return (TS_KEY_UP);
	case KEY_LEFT:		return (TS_KEY_LEFT);
	case KEY_RIGHT:		return (TS_KEY_RIGHT);
	case KEY_HOME:		return (TS_KEY_HOME);
	case KEY_END:		return (TS_KEY_END);
	case KEY_NPAGE:		return (TS_KEY_NPAGE);
	case KEY_PPAGE:		return (TS_KEY_PPAGE);
	case KEY_IC:		return (TS_KEY_IC);
	case KEY_EIC:		return (TS_KEY_EIC);
	case KEY_DC:		return (TS_KEY_DC);
	case KEY_DL:		return (TS_KEY_DL);
	case KEY_BACKSPACE:	return (TS_KEY_BACKSPACE);
	case KEY_ENTER:		return (TS_KEY_ENTER);
	case KEY_SLEFT:		return (TS_KEY_SLEFT);
	case KEY_SRIGHT:	return (TS_KEY_SRIGHT);
	case KEY_SR:		return (TS_KEY_SR);
	case KEY_SF:		return (TS_KEY_SF);
	case KEY_SFIND:		return (TS_KEY_SFIND);
	case KEY_HELP:		return (TS_KEY_HELP);
	case KEY_SUSPEND:	return (TS_KEY_SUSPEND);
	case KEY_RESIZE:	return (TS_KEY_RESIZE);
	}
	return (k);
}
