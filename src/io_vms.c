/* #######################################################################
 * io_vms.c - TextStar I/O backend: OpenVMS (SMG).
 * purpose:
 *     A curses-less backend implementing the terminal-independent ts_
 *     surface declared in ts.h on DEC's Screen Management facility
 *     (SMG$), the native terminal layer of OpenVMS: cell-diff updates
 *     built for VT terminals on serial lines, escape-sequence and
 *     keypad decoding included. Target: OpenVMS 5.5 on VAX, built
 *     with DEC C (Compaq C) 6.4.
 * notes:
 *     WINDOWS ARE SMG VIRTUAL DISPLAYS: one each for the status
 *     line, the tab ruler and the edit window, pasted at the same
 *     screen geometry the curses backend uses. The prompt window
 *     shares the edit display's first row (that is the curses
 *     geometry too - they overlap) and keeps its own tracked cursor;
 *     the persistent-help slot stays uncreated (dead code upstream,
 *     same as the curses backend). Because a display has ONE cursor
 *     but a ts_win has its own, the backend tracks row/column and
 *     attribute state per window in static arrays and converts to
 *     SMG's 1-based coordinates at the write.
 *
 *     INPUT IS SMG-ONLY (SMG$READ_KEYSTROKE): the facility has no
 *     non-blocking read, so ts_peek_key sees only this backend's
 *     pushback stack, and the macro replay's type-ahead suppression
 *     degrades - ESC/^U abort a replay at pass boundaries instead of
 *     mid-pass, and keys typed during a replay are read after it
 *     ends. The DEL key needs no peek on VMS: SMG decodes the
 *     terminal's CSI 3~ into SMG$K_TRM_DELETE, so a lone ESC is the
 *     only escape byte ever delivered and the ^K-substitute menu
 *     opens exactly as on a kdch1 terminfo.
 *
 *     EVERY SMG$K_TRM_* CODE THE TARGET'S SMGTRM.H NAMES must appear
 *     in the_key()'s switch (mapped, or deliberately unmapped) so no
 *     terminator code can masquerade as a character; codes whose
 *     names may not exist in VMS 5.5 headers carry #ifndef fallback
 *     defines like the ULTRIX key codes do in io_curses.c.
 *
 *     BUILD (DEC C 6.4, OpenVMS 5.5 - the maintainer builds
 *     manually): $ CC IO_VMS and the core sources, then
 *         $ LINK TS,IO_VMS,BLOCKS,EDIT,MACRO,COMMAND,FILES,SEARCH,
 *             DATA,HELP,DISPLAY,TS.OPT/OPTIONS
 *     with ts.opt (tree root, travels with the sources) containing
 *         SYS$LIBRARY:SMGSHR.EXE/SHARE
 *     A shareable image CANNOT sit in the LINK input list itself:
 *     the linker parses it as an object module there and rejects it
 *     with illegal-record errors - the options file is the only way.
 *     descrip.h and smgdef.h ship with DEC C, and smgdef.h carries
 *     the SMG$K_TRM_* codes; smgtrm.h does not exist on this install
 *     (hardware-verified). The runtime instrument for SMG trouble is
 *     tests/vmsprobe.c - every SMG step alone, condition values
 *     printed, nothing of TextStar in between.
 *
 *     HARDWARE-PASS CHECKLIST (what cannot be verified off the VAX):
 *     - RESOLVED 2026-12-11: smgtrm.h does not exist on the target,
 *       smgdef.h carries the SMG$K_TRM_* codes. Still open: the
 *       promise that terminator codes never overlap 0x00-0xFF (the
 *       the_key() maps by name; a collision would shadow the
 *       WordStar control keys),
 *     - SMG$END_PASTEBOARD_UPDATE: diff-based output (wanted) or a
 *       full repaint (serial-line traffic and flicker on every
 *       keystroke - report back),
 *     - SMG$PUT_CHARS' rendition-set argument (BOLD/REVERSE/
 *       UNDERLINE) - if the argument is ignored on this vintage,
 *       attributes go missing silently; the fallback would map bold
 *       to reverse,
 *     - SMG$RING_BELL's argument (display id vs pasteboard id),
 *     - a lone ESC's delivery timing through SMG's escape decoder,
 *     - Ctrl-C/Ctrl-Y alert behavior (no SIGINT semantics; a
 *       SYS$DCLEXH exit handler for the crash-save is the noted
 *       follow-up).
 * ####################################################################### */

#include "ts.h"

/* smgdef.h carries the video rendition flags AND the SMG$K_TRM_*
 * terminator codes on the target (DEC C 6.4, OpenVMS 5.5): there is
 * no smgtrm.h on that install (hardware-verified). */
#include <descrip.h>
#include <smgdef.h>

/* This file ships its own prototypes for the SMG routines: the
 * calls pass the FULL documented argument list with a literal 0 for
 * every omitted optional argument - an argument list entry of 0
 * means "absent" per the VMS calling convention, and a callee
 * ignores extra entries, so a generous list is safe even where the
 * exact arity is not confirmed. By-reference longword arguments are
 * pointers (int and unsigned long are the same 32-bit longword on
 * the VAX). The first hardware build bound 10 of the then-11 SMG
 * references implicitly and the runtime produced a garbage status -
 * exactly what tests/vmsprobe.c was written to isolate. If a later
 * round switches to DEC C's own <smg$routines.h>, define
 * VMS_SMG_ROUTINES_DECLARED and this block disappears. */
#ifndef VMS_SMG_ROUTINES_DECLARED
extern int smg$create_pasteboard (int *, int *, int *,
	int *, int *, int *, int *);
extern int smg$create_virtual_display (int *, int *, int *,
	int *, int *, int *);
extern int smg$paste_virtual_display (int *, int *, int *, int *);
extern int smg$delete_virtual_display (int *);
extern int smg$delete_pasteboard (int *, int *);
extern int smg$put_chars (int *, struct dsc$descriptor_s *,
	int *, int *, int *, int *, int *, int *, int *);
extern int smg$erase_display (int *, int *, int *, int *, int *);
extern int smg$set_cursor_abs (int *, int *, int *);
/* The physical flush: OpenVMS 5.5's SMG does not export
 * SMG$UPDATE_DISPLAY (the first hardware build resolved 10 of this
 * file's 11 SMG references and not that one - the routine is a later
 * addition). There the batch is flushed with the BEGIN/END_PASTEBOARD_
 * UPDATE pair; later VMS versions can define VMS_SMG_USE_UPDATE_
 * DISPLAY for the single call. */
#ifndef VMS_SMG_USE_UPDATE_DISPLAY
extern int smg$begin_pasteboard_update (int *);
extern int smg$end_pasteboard_update (int *);
#else
extern int smg$update_display (int *);
#endif
extern int smg$read_keystroke (int *, unsigned int *,
	int *, int *, int *, int *, int *, int *, int *, int *);
extern int smg$ring_bell (int *);
#endif

/* The editing-key terminator codes may not be in VMS 5.5's SMGTRM.H
 * (the hardware pass verifies). A fallback value can never be
 * produced by the terminal, so the switch case is simply dead until
 * the real header supplies the code - the ULTRIX pattern. */
#ifndef SMG$K_TRM_E1
# define SMG$K_TRM_E1 0x7f01
#endif
#ifndef SMG$K_TRM_E2
# define SMG$K_TRM_E2 0x7f02
#endif
#ifndef SMG$K_TRM_E3
# define SMG$K_TRM_E3 0x7f03
#endif
#ifndef SMG$K_TRM_E4
# define SMG$K_TRM_E4 0x7f04
#endif
#ifndef SMG$K_TRM_E5
# define SMG$K_TRM_E5 0x7f05
#endif
#ifndef SMG$K_TRM_E6
# define SMG$K_TRM_E6 0x7f06
#endif
#ifndef SMG$K_TRM_DELETE
# define SMG$K_TRM_DELETE 0x7f07
#endif

static int dsp[TS_WIN_COUNT];	/* SMG virtual display ids	*/
static int have[TS_WIN_COUNT];	/* the window is writable	*/
static int wrow[TS_WIN_COUNT];	/* tracked cursor, 0-based	*/
static int wcol[TS_WIN_COUNT];	/*   "      "      "       "	*/
static unsigned wattr[TS_WIN_COUNT];	/* attr state per window */

static int pbid = 0;		/* the pasteboard id		*/

/* The pushback stack served by ts_read_key/ts_peek_key (the ULTRIX
 * ungetch shim's pattern, at the io layer). ts_peek_key CONSUMES -
 * key_scan's ESC probe and macro_drain's drain loop both rely on
 * that (they unread what they do not want). */
static int pstack[8];
static int pcount = 0;

int	TS_COLS = 80;			/* The terminal's width  */
int	TS_LINES = 24;			/*   and height          */

static int the_display (int w);
static int the_rend (unsigned attr);
static void put_text (int w, char *s, int len, unsigned attr);
static void place_cursor (int w);
static void the_output (void);
static void the_create (int w, int rows, int cols, int srow, int scol);
static int the_key (int k);

/* #######################################################################
 * static int the_display (int w)
 * purpose:
 *     Map a ts_win onto the SMG virtual display that owns its cells:
 *     the prompt window shares the edit display's first row, every
 *     other window has its own display.
 * returns:
 *     The index into the dsp[] array.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
static int the_display (int w)
{
	if (w == TS_WIN_PROMPT)
	{
		return (TS_WIN_EDIT);
	}
	return (w);
}
/* #######################################################################
 * static int the_rend (unsigned attr)
 * purpose:
 *     Map the core's TS_ATTR_* bits onto SMG's video rendition bits.
 * returns:
 *     The rendition mask for smg$put_chars' rendition-set argument.
 * parameters:
 *     unsigned attr: the TS_ATTR_* bits.
 * notes:
 *     SMG$M_BLINK exists but has no TS_ATTR_* counterpart - the
 *     editor is monochrome by design.
 * ####################################################################### */
static int the_rend (unsigned attr)
{
	int	r;

	r = 0;
	if (attr & TS_ATTR_BOLD)
	{
		r |= SMG$M_BOLD;
	}
	if (attr & TS_ATTR_UL)
	{
		r |= SMG$M_UNDERLINE;
	}
	if (attr & TS_ATTR_REV)
	{
		r |= SMG$M_REVERSE;
	}
	return (r);
}
/* #######################################################################
 * static void put_text (int w, char *s, int len, unsigned attr)
 * purpose:
 *     The one cell writer: paint len bytes at the window's tracked
 *     cursor with an explicit rendition and advance the tracked
 *     column. Everything the core draws funnels through here.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     char *s: the bytes (printable - the core renders control
 *         characters itself, exactly as it does for curses).
 *     int len: the byte count (clipped to the display's width).
 *     unsigned attr: the TS_ATTR_* bits to wear.
 * notes:
 *     The descriptor is a reused static: SMG copies the text
 *     synchronously inside the call. The write is clipped at the
 *     right edge (no wrap - the editor's geometry never wraps); the
 *     SMG status is left unchecked like a curses waddch's.
 * ####################################################################### */
static void put_text (int w, char *s, int len, unsigned attr)
{
	static struct dsc$descriptor_s d;
	int	rend;
	int	row;
	int	col;
	int	avail;

	if (!have[w] || len <= 0)
	{
		return;
	}
	if (wcol[w] < 0)
	{
		wcol[w] = 0;
	}
	avail = TS_COLS - wcol[w];
	if (avail <= 0)
	{
		return;				/* past the right edge: clip */
	}
	if (len > avail)
	{
		len = avail;
	}
	d.dsc$w_length = (unsigned short) len;
	d.dsc$b_dtype = DSC$K_DTYPE_T;
	d.dsc$b_class = DSC$K_CLASS_S;
	d.dsc$a_pointer = s;
	row = wrow[w] + 1;			/* SMG counts from 1 */
	col = wcol[w] + 1;
	rend = the_rend (attr);
	smg$put_chars (&dsp[the_display (w)], &d, &len, &row, &col, 0,
		&rend, 0, 0);
	wcol[w] += len;
}
/* #######################################################################
 * static void place_cursor (int w)
 * purpose:
 *     Make window w the owner of the physical cursor (at its tracked
 *     position) for the next pasteboard update - the leaveok
 *     contract in backend form.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     The status and ruler windows NEVER own the cursor (their
 *     refreshes must not move it - the flicker fix); the edit and
 *     prompt windows are editing surfaces and do. SMG has no cursor
 *     travel during cell writes, so nothing else is needed.
 * ####################################################################### */
static void place_cursor (int w)
{
	int	row;
	int	col;

	if (w == TS_WIN_STATUS || w == TS_WIN_RULER)
	{
		return;
	}
	if (!have[TS_WIN_EDIT])
	{
		return;
	}
	row = wrow[w] + 1;			/* SMG counts from 1 */
	col = wcol[w] + 1;
	smg$set_cursor_abs (&dsp[the_display (w)], &row, &col);
}
/* #######################################################################
 * static void the_output (void)
 * purpose:
 *     The physical flush: output the batched pasteboard changes and
 *     start the next batch (SMG$UPDATE_DISPLAY on later VMS).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     On OpenVMS 5.5 SMG$END_PASTEBOARD_UPDATE outputs what changed
 *     since the matching SMG$BEGIN_PASTEBOARD_UPDATE, and BEGIN re-
 *     arms the deferral - together the 5.5 form of the later
 *     SMG$UPDATE_DISPLAY. The hardware pass verifies that the END is
 *     diff-based (a full repaint would show as serial-line traffic
 *     and flicker on every keystroke).
 * ####################################################################### */
static void the_output (void)
{
#ifdef VMS_SMG_USE_UPDATE_DISPLAY
	smg$update_display (&pbid);
#else
	smg$end_pasteboard_update (&pbid);
	smg$begin_pasteboard_update (&pbid);
#endif
}
/* #######################################################################
 * static void the_create (int w, int rows, int cols, int srow, int scol)
 * purpose:
 *     Create window w's virtual display (rows x cols) and paste it
 *     at screen row srow, column scol; reset the window's tracked
 *     cursor and attribute state.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int rows, int cols: the display's size.
 *     int srow, int scol: the paste position (0-based screen
 *         coordinates, converted here).
 * notes:
 *     A failed create leaves have[w] clear, so every write into the
 *     window no-ops - the main() width check reports the terminal
 *     problem anyway.
 * ####################################################################### */
static void the_create (int w, int rows, int cols, int srow, int scol)
{
	int	d;
	int	prow;
	int	pcol;
	int	status;

	prow = srow + 1;			/* SMG counts from 1 */
	pcol = scol + 1;
	status = smg$create_virtual_display (&rows, &cols, &d, 0, 0, 0);
	if (!(status & 1))
	{
		return;
	}
	dsp[w] = d;
	smg$paste_virtual_display (&d, &pbid, &prow, &pcol);
	have[w] = 1;
	wrow[w] = 0;
	wcol[w] = 0;
	wattr[w] = TS_ATTR_NORMAL;
}
/* #######################################################################
 * void ts_term_init (void)
 * purpose:
 *     Bring the terminal up: the SMG pasteboard, the three virtual
 *     displays (status, ruler, edit - the prompt shares the edit
 *     display's first row), and the no-flicker cursor contract for
 *     the status and ruler windows.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Reads helplines (the help overlay's height) and writes
 *     editlines and TS_COLS/TS_LINES. The caller checks TS_COLS
 *     against its minimum afterwards. A dead pasteboard exits with a
 *     message - initscr()'s precedent; there is nothing to edit on.
 * ####################################################################### */
void ts_term_init (void)
{
	int	rows;
	int	cols;
	int	status;

	rows = 0;
	cols = 0;
	status = smg$create_pasteboard (&pbid, &rows, &cols, 0, 0, 0, 0);
	if (!(status & 1) || rows < 1 || cols < 1)
	{
		fprintf (stderr, "TextStar: cannot set up the terminal (SMG pasteboard).\n");
		fprintf (stderr, "TextStar: SMG status = %08X, size = %dx%d\n",
			(unsigned int) status, rows, cols);
		exit (1);
	}

	TS_COLS = cols;
	TS_LINES = rows;

	editlines = TS_LINES - helplines - 2;	/* Status line + ruler on top */

#ifndef VMS_SMG_USE_UPDATE_DISPLAY
	smg$begin_pasteboard_update (&pbid);	/* Defer physical output -
						 * the flush is the_output() */
#endif

	/* Set up the windows: */
	the_create (TS_WIN_STATUS, 1, TS_COLS, 0, 0);		/* Top line */
	the_create (TS_WIN_RULER, 1, TS_COLS, 1, 0);		/* Tab ruler */
	the_create (TS_WIN_EDIT, editlines, TS_COLS, helplines + 2, 0);
	/* The prompt overlaps the edit window's first row: it shares
	 * the edit display and keeps only its own cursor state. */
	have[TS_WIN_PROMPT] = 1;
	wrow[TS_WIN_PROMPT] = 0;
	wcol[TS_WIN_PROMPT] = 0;
	wattr[TS_WIN_PROMPT] = TS_ATTR_NORMAL;
	/* TS_WIN_HELP stays uncreated - the persistent help window is
	 * dead code upstream (never assigned in the curses backend). */

	ts_cursor_visible (1);
}
/* #######################################################################
 * void ts_term_layout (void)
 * purpose:
 *     Recreate the window geometry after the help overlay's height
 *     changed (toggle_help): the edit display (and with it the
 *     prompt's row) is destroyed and recreated; the status and ruler
 *     displays keep their geometry.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Reads helplines, writes editlines.
 * ####################################################################### */
void ts_term_layout (void)
{
	if (!have[TS_WIN_EDIT])
	{
		return;
	}
	smg$delete_virtual_display (&dsp[TS_WIN_EDIT]);
	have[TS_WIN_EDIT] = 0;
	have[TS_WIN_PROMPT] = 0;
	editlines = TS_LINES - helplines - 2;	/* Status line + ruler on top */
	the_create (TS_WIN_EDIT, editlines, TS_COLS, helplines + 2, 0);
	have[TS_WIN_PROMPT] = 1;
	wrow[TS_WIN_PROMPT] = 0;
	wcol[TS_WIN_PROMPT] = 0;
	wattr[TS_WIN_PROMPT] = TS_ATTR_NORMAL;
}
/* #######################################################################
 * void ts_term_done (void)
 * purpose:
 *     Give the terminal back: the displays out, the pasteboard out
 *     (SMG restores the terminal it saved at create). Used by the
 *     normal quit paths and by the error and signal handlers (which
 *     run after this and must not paint).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void ts_term_done (void)
{
	int	i;

	for (i = 0; i < TS_WIN_COUNT; i++)
	{
		if (have[i] && the_display (i) == i && dsp[i] != 0)
		{
			smg$delete_virtual_display (&dsp[i]);
			dsp[i] = 0;
		}
		have[i] = 0;
	}
	if (pbid != 0)
	{
#ifndef VMS_SMG_USE_UPDATE_DISPLAY
		smg$end_pasteboard_update (&pbid);	/* close any open batch */
#endif
		smg$delete_pasteboard (&pbid, 0);
		pbid = 0;
	}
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
 * notes:
 *     Tracked only - the physical cursor is placed at flush/refresh
 *     (and only for the editing surfaces, see place_cursor()).
 * ####################################################################### */
void ts_set_cursor (int w, int row, int col)
{
	wrow[w] = row;
	wcol[w] = col;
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
	wattr[w] = attr;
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
	wattr[w] |= attr;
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
	wattr[w] &= ~attr;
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
	static char one[1];

	one[0] = (char) ch;
	put_text (w, one, 1, wattr[w]);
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
	put_text (w, s, (int) strlen (s), wattr[w]);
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
	static char one[1];

	one[0] = (char) ch;
	put_text (w, one, 1, attr);
}
/* #######################################################################
 * void ts_clrtoeol (int w)
 * purpose:
 *     Clear window w from the cursor to the end of the row (with
 *     the window's background, not the attribute state); the cursor
 *     does not move.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     Painted as blanks (display.c's own workaround for older
 *     curses) instead of SMG$ERASE_DISPLAY's bounding rectangle:
 *     blanks use only the one SMG primitive whose signature is
 *     certain, and SMG's cell diff makes no-op blanks free on the
 *     wire.
 * ####################################################################### */
void ts_clrtoeol (int w)
{
	static char run[512];
	int	col;
	int	n;

	if (!have[w])
	{
		return;
	}
	n = TS_COLS - wcol[w];
	if (n <= 0)
	{
		return;
	}
	if (n > (int) sizeof (run))
	{
		n = (int) sizeof (run);
	}
	memset (run, ' ', n);
	col = wcol[w];
	put_text (w, run, n, TS_ATTR_NORMAL);
	wcol[w] = col;			/* clrtoeol does not move the cursor */
}
/* #######################################################################
 * void ts_erase (int w)
 * purpose:
 *     Clear window w entirely; the cursor does not move.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     The prompt window is one row of a shared display, so it erases
 *     as blanks instead of a whole-display erase.
 * ####################################################################### */
void ts_erase (int w)
{
	int	col;

	if (!have[w])
	{
		return;
	}
	if (w == TS_WIN_PROMPT)
	{
		col = wcol[w];
		wcol[w] = 0;
		ts_clrtoeol (w);
		wcol[w] = col;
		return;
	}
	smg$erase_display (&dsp[w], 0, 0, 0, 0);
}
/* #######################################################################
 * void ts_rule (int w, unsigned attr)
 * purpose:
 *     Draw a horizontal rule across window w's full width at the
 *     cursor's row: the curses backend uses its line-drawing
 *     character, a plain backend uses dashes.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the attribute bits.
 * ####################################################################### */
void ts_rule (int w, unsigned attr)
{
	int	i;

	for (i = 0; i < TS_COLS; i++)
	{
		ts_put_cell (w, '-', attr);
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
 * notes:
 *     No-op on SMG: the prompt writes into the edit display itself,
 *     there is no second window to keep in step.
 * ####################################################################### */
void ts_copy_bg (void)
{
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
 * notes:
 *     No-op on SMG: the prompt is not a second window over the edit
 *     display, so there is no overlay bookkeeping to refresh.
 * ####################################################################### */
void ts_touch (int w)
{
	(void) w;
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
 * notes:
 *     No-op on SMG: virtual display writes are always virtual, the
 *     pasteboard update happens once at ts_flush/ts_read_key.
 * ####################################################################### */
void ts_update (int w)
{
	(void) w;
}
/* #######################################################################
 * void ts_flush (void)
 * purpose:
 *     One physical update for everything queued: cell diffs are
 *     written and the terminal cursor ends at the edit window's
 *     cursor position.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     SMG's pasteboard output is diff-based (its whole design point
 *     on 9600-baud VTs), so the flicker/speed architecture holds
 *     without the curses leaveok/idlok machinery - the hardware pass
 *     verifies the batch END behaves that way on 5.5.
 * ####################################################################### */
void ts_flush (void)
{
	place_cursor (TS_WIN_EDIT);
	the_output ();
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
 * notes:
 *     The status and ruler windows still never own the cursor (the
 *     leaveok contract, place_cursor()).
 * ####################################################################### */
void ts_refresh (int w)
{
	place_cursor (w);
	the_output ();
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
 * notes:
 *     No-op on SMG: there are no hardware line ops to permit - the
 *     core repaints the affected rows itself (the non-DOS paths).
 * ####################################################################### */
void ts_scroll_ok (int w, int on)
{
	(void) w;
	(void) on;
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
 * notes:
 *     No-op on SMG: like the UNIX paths, the core repaints instead
 *     (display.c's virtual-screen logic).
 * ####################################################################### */
void ts_delete_line (int w)
{
	(void) w;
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
 * notes:
 *     No-op on SMG: like the UNIX paths, the core repaints instead
 *     (display.c's virtual-screen logic).
 * ####################################################################### */
void ts_insert_line (int w)
{
	(void) w;
}
/* #######################################################################
 * int ts_read_key (int w)
 * purpose:
 *     Read one key: blocking; the extended codes are translated to
 *     TS_KEY_*, 0x00-0xFF pass through as characters. Reading
 *     refreshes w if it is changed (the curses contract).
 * returns:
 *     The key code (a character or a TS_KEY_*), or -1 on a failed
 *     read (the curses ERR pass-through; the caller beeps).
 * parameters:
 *     int w: the ts_win window (its refresh is the point).
 * notes:
 *     The pushback stack is served first (the ULTRIX pattern).
 *     smg$read_keystroke's terminator code is documented as word
 *     unsigned - it lands in a pre-zeroed longword here, which is
 *     safe under either size convention.
 * ####################################################################### */
int ts_read_key (int w)
{
	unsigned int term;
	int	status;

	if (pcount > 0)
	{
		return (pstack[--pcount]);
	}
	place_cursor (w);
	the_output ();
	term = 0;
	status = smg$read_keystroke (&pbid, &term, 0, 0, 0, 0, 0, 0, 0, 0);
	if (!(status & 1))
	{
		return (-1);
	}
	return (the_key ((int) term));
}
/* #######################################################################
 * int ts_peek_key (void)
 * purpose:
 *     Look at the input queue: the next key if one is waiting, -1 if
 *     the queue is empty. The key is CONSUMED - the callers unread
 *     what they do not want.
 * returns:
 *     The key code, or -1.
 * parameters:
 *     None.
 * notes:
 *     SMG has no non-blocking read, so only the pushback stack is
 *     visible: terminal type-ahead cannot be peeked. The macro
 *     replay's type-ahead suppression degrades accordingly (see the
 *     file header); key_scan's ESC probe is unaffected - SMG never
 *     delivers escape-sequence tails, so a lone ESC peeks -1 and the
 *     menu opens.
 * ####################################################################### */
int ts_peek_key (void)
{
	if (pcount > 0)
	{
		return (pstack[--pcount]);
	}
	return (-1);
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
 * notes:
 *     LIFO, like ungetch: key_scan pushes the ESC probe's tail back
 *     in reverse and reads it in the original order. A full stack
 *     drops the key (the curses ungetch behavior on the ULTRIX
 *     shim); the callers never push more than three.
 * ####################################################################### */
void ts_unread_key (int k)
{
	if (pcount < 8)
	{
		pstack[pcount++] = k;
	}
}
/* #######################################################################
 * void ts_beep (void)
 * purpose:
 *     Audio bell.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Takes the edit display's id (SMG rings the bell of the
 *     display's pasteboard) - a hardware-pass checklist item.
 * ####################################################################### */
void ts_beep (void)
{
	if (have[TS_WIN_EDIT])
	{
		smg$ring_bell (&dsp[TS_WIN_EDIT]);
	}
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
 * notes:
 *     No-op on SMG: the cursor moves only at our explicit
 *     set-cursor calls (place_cursor), so there is no travel during
 *     writes to hide - the flicker architecture holds structurally,
 *     like DEC curses' missing curs_set on ULTRIX.
 * ####################################################################### */
void ts_cursor_visible (int on)
{
	(void) on;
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
	return ("OpenVMS SMG pasteboard (VT terminal)");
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
 *     Every SMG$K_TRM_* code the target's SMGTRM.H names must
 *     appear here (mapped or deliberately unmapped) so no terminator
 *     code can masquerade as a character; the terminator codes are
 *     required never to overlap 0x00-0xFF - a hardware-pass
 *     checklist item. -1 (nothing waiting) passes through as -1.
 * ####################################################################### */
static int the_key (int k)
{
	switch (k)
	{
	case SMG$K_TRM_UP:		return (TS_KEY_UP);
	case SMG$K_TRM_DOWN:	return (TS_KEY_DOWN);
	case SMG$K_TRM_LEFT:	return (TS_KEY_LEFT);
	case SMG$K_TRM_RIGHT:	return (TS_KEY_RIGHT);
	case SMG$K_TRM_E1:		return (TS_KEY_HOME);	/* Find	  */
	case SMG$K_TRM_E2:		return (TS_KEY_IC);	/* Ins Here */
	case SMG$K_TRM_E3:		return (TS_KEY_DC);	/* Remove	  */
	case SMG$K_TRM_DELETE:	return (TS_KEY_DC);	/* the x] key */
	case SMG$K_TRM_E4:		return (TS_KEY_END);	/* Select  */
	case SMG$K_TRM_E5:		return (TS_KEY_PPAGE);	/* Prev Scr */
	case SMG$K_TRM_E6:		return (TS_KEY_NPAGE);	/* Next Scr */
	case SMG$K_TRM_ENTER:	return (TS_KEY_ENTER);
	case SMG$K_TRM_PF1:		/* PF keys, keypad, comma/minus/   */
	case SMG$K_TRM_PF2:		/* period: no WordStar meaning -   */
	case SMG$K_TRM_PF3:		/* deliberately unmapped, the      */
	case SMG$K_TRM_PF4:		/* caller's key_err beeps.	   */
	case SMG$K_TRM_KP0:
	case SMG$K_TRM_KP1:
	case SMG$K_TRM_KP2:
	case SMG$K_TRM_KP3:
	case SMG$K_TRM_KP4:
	case SMG$K_TRM_KP5:
	case SMG$K_TRM_KP6:
	case SMG$K_TRM_KP7:
	case SMG$K_TRM_KP8:
	case SMG$K_TRM_KP9:
	case SMG$K_TRM_COMMA:
	case SMG$K_TRM_MINUS:
	case SMG$K_TRM_PERIOD:	return (k);
	}
	return (k);
}
