/* #######################################################################
 * display.c - TextStar curses output.
 * purpose:
 *     Everything the user sees: the status line (file name, cursor
 *     position, toggles), the prompt/warning line, the text repaint
 *     machinery (dsp_line/disp_page/display driven by the disp_mode
 *     ordinal), the help screens and the small user-feedback helpers
 *     (beep-and-message errors).
 * notes:
 *     Commands never paint text themselves; they set disp_mode (an
 *     ORDERED enum - higher values mean bigger repaints) and the main
 *     loop calls display(), which decides between one-line updates,
 *     line inserts/deletes, scrolls and full pages.
 * ####################################################################### */

#include "ts.h"
#include <stdarg.h>

/* #######################################################################
 * void val_err (void)
 * purpose:
 *     Feedback for an invalid numeric value typed by the user
 *     (goto line, margin, tab width).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void val_err (void)
{
	beep ();
	prompt_key ("error: numeral expected ");
}

/* #######################################################################
 * void not_found (void)
 * purpose:
 *     Feedback for a failed string search.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void not_found (void)
{
	beep ();
	prompt_key ("search text not found ");
}
/* #######################################################################
 * int blk_err (char level)
 * purpose:
 *     Check that a block operation may run: either no block is marked
 *     (markers outside the text) or - for operations that act at the
 *     cursor (level > 1) - the cursor sits inside the marked block.
 *     Beeps and reports "error: block range invalid" when the
 *     operation must not run.
 * returns:
 *     1 = error, refuse the operation; 0 = ok.
 * parameters:
 *     char level: 1 = only check the markers' validity; 2+ = also
 *     reject when the cursor is inside the block.
 * ####################################################################### */
int blk_err (char level)
{
	if (((level > 1) &&
	     (gap_end > blk_beg) &&
	     (gap_end <= blk_end))	|| 					/* In block */
	    (blk_beg < txt_beg) || (blk_end > txt_end))	/* No block */
	{
		beep ();
		prompt_key ("error: block range invalid ");
		return (1);
	}
	else
	{
		return (0);	/* no errors */
	}
}
/* #######################################################################
 * void key_err (void)
 * purpose:
 *     Feedback for an unrecognized command key.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void key_err (void)
{
	beep ();
	prompt_key ("warning: unknown key command ");
}
/* #######################################################################
 * void tpa_err (void)
 * purpose:
 *     Feedback for out-of-memory conditions (buffer allocation, text
 *     insertion with no gap space left).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void tpa_err (void)
{
	beep ();
	prompt_key ("error: out of memory ");
}
/* #######################################################################
 * char abandon (void)
 * purpose:
 *     Ask the user whether modified text may be abandoned (quit, new
 *     file). Prompts "File modified; Abandon (Y/N)?", defaulting to N.
 * returns:
 *     'Y' when the user confirmed (uppercased), any other character
 *     (typically N) otherwise.
 * parameters:
 *     None.
 * notes:
 *     Callers compare the result against 'Y'; echoing the confirmed
 *     Y keeps the prompt line honest.
 * ####################################################################### */
char abandon (void)
{
	int	c;

	c = toupper (prompt_key ("File modified; Abandon (Y/N)? N\b"));
	if (c == 'Y')
	{
		wechochar (promptwin, c);
	}
	return (c);
}
#ifdef ULTRIX
/* ================ ULTRIX cursesX compatibility shims =================== */
/* DEC's libcursesX.a implements neither ungetch nor curs_set (the
 * prototypes live in ts.h). TextStar needs exactly two behaviors:
 * the ESC-sequence peek pushback (key_scan) and the cursor-
 * visibility bracket around display()'s update. */

static int ustack[8];			/* The ungetch pushback (LIFO) */
static int ucount = 0;

/* #######################################################################
 * int ungetch (int c)
 * purpose:
 *     The ULTRIX cursesX compatibility shim: push one key code back
 *     onto TextStar's own LIFO stack; wait_key() serves it before
 *     reading the terminal. key_scan's ESC-sequence peek pushes up
 *     to three bytes back and the menu's first wait_key() consumes
 *     them.
 * returns:
 *     OK, or ERR when the stack is full.
 * parameters:
 *     int c: the key code (already keypad-translated).
 * notes:
 *     The pushback can only pend between key_scan's ESC peek and
 *     the menu's first read - no other reader can race it.
 * ####################################################################### */
int ungetch (int c)
{
	if (ucount >= 8)
	{
		return (ERR);
	}
	ustack[ucount++] = c;
	return (OK);
}

/* #######################################################################
 * int curs_set (int mode)
 * purpose:
 *     The ULTRIX cursesX compatibility shim: DEC's curses has no
 *     cursor-visibility control, so this is a documented no-op -
 *     the same limitation class as terminals without the civis
 *     capability.
 * returns:
 *     OK always (the callers ignore the return in any case).
 * parameters:
 *     int mode: 0 = invisible, 1 = visible (ignored).
 * ####################################################################### */
int curs_set (int mode)
{
	(void) mode;
	return (OK);
}
#endif

/* #######################################################################
 * int wait_key (void)
 * purpose:
 *     Await one keystroke, reading from the prompt window.
 * returns:
 *     The key code as curses reports it (ASCII or extended KEY_*).
 * parameters:
 *     None.
 * notes:
 *     The two-key menus (^Q/^K/^O) take their second key here so the
 *     help-window repaint does not steal focus. On ULTRIX the
 *     ungetch() pushback stack is served first. The read itself goes
 *     through the ts_getkey() funnel - during a replay the macro
 *     feed is served before the terminal is touched.
 * ####################################################################### */
int wait_key (void)
{
#ifdef ULTRIX
	if (ucount > 0)				/* The ungetch pushback first */
	{
		return (ustack[--ucount]);
	}
#endif
	return (ts_getkey (promptwin));
}
/* ===================== MACRO RECORD / REPLAY =================== */

#define MACRO_MAX 1024			/* The replay buffer's hard limit */

static int macro_buf[MACRO_MAX];	/* The recorded keystrokes */
static int macro_len = 0;		/* Recorded key count */
static int macro_idx = 0;		/* Replay read index */
static int macro_reps = 0;		/* Passes still to run */
static int macro_until = FALSE;		/* '*': replay until EOF/error */
static int recording = FALSE;		/* Capturing live keystrokes */
static int replaying = FALSE;		/* Serving keys from macro_buf */
static int macro_errflag = FALSE;	/* A replayed command showed an
					 * "error:"/"warning:" message */

/* #######################################################################
 * static void macro_drain (void)
 * purpose:
 *     Discard all type-ahead waiting in the terminal buffer. Used
 *     while a macro replays: every key the user types during the
 *     replay is suppressed so it cannot interfere with the
 *     execution - except ESC and ^U, which ABORT the replay (the
 *     aborting key itself is swallowed; the macro is kept).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Peeks the terminal with a raw nodelay wgetch - the macro feed
 *     lives above curses and cannot be reached. With the replay
 *     already ended, the ESC/^U case is inert and the drain is a
 *     plain discard (the natural-end caller relies on that).
 * ####################################################################### */
static void macro_drain (void)
{
	int	k;

	do
	{
		nodelay (editwin, TRUE);
		k = wgetch (editwin);
		nodelay (editwin, FALSE);
		if (k != ERR && replaying && (k == ESC || k == CNTRL_U))
		{
			replaying = FALSE;	/* The user aborts the replay */
		}
	}
	while (k != ERR);
}
/* #######################################################################
 * static void macro_pass_end (void)
 * purpose:
 *     The pass-boundary decision, shared by the funnel and key_scan's
 *     entry check: an exhausted feed either starts the next pass
 *     (a numbered count, or '*' mode while text remains after the
 *     cursor and no error fired) or ends the replay. An ending
 *     replay drains the type-ahead first, so nothing typed during
 *     the replay leaks into normal editing.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Never paints: the caller lets display() do the repaint, so the
 *     PLY indicator clears and the cursor lands in the text in the
 *     same update (a paint here would leave the cursor in the top
 *     bar while the next read blocks).
 * ####################################################################### */
static void macro_pass_end (void)
{
	macro_idx = 0;
	if (macro_until)
	{
		if (macro_errflag || gap_end >= txt_end)
		{
			replaying = FALSE;
		}
	}
	else if (--macro_reps <= 0)
	{
		replaying = FALSE;
	}
	if (!replaying)
	{
		macro_drain ();		/* Drop the replay's type-ahead */
	}
}
/* #######################################################################
 * int macro_entry (void)
 * purpose:
 *     key_scan's entry-side replay handling, run before any key is
 *     read: suppress type-ahead (macro_drain - ESC/^U abort), then
 *     take the pass boundary. Returns 1 when the replay just ended
 *     or was aborted: key_scan returns without reading, and the main
 *     loop's display() repaints - the PLY indicator clears at once
 *     and the hardware cursor is placed back in the text.
 * returns:
 *     1 = the replay ended, key_scan must return; 0 = read on (the
 *     feed is active again or the replay is over and gone).
 * parameters:
 *     None.
 * ####################################################################### */
int macro_entry (void)
{
	if (!replaying)
	{
		return (0);
	}
	macro_drain ();				/* Suppress type-ahead; ESC/^U abort */
	if (replaying && macro_idx >= macro_len)
	{
		macro_pass_end ();		/* The pass is done: end or restart */
	}
	return (!replaying);
}
/* #######################################################################
 * int macro_replaying (void)
 * purpose:
 *     Whether a macro replay is running - key_scan's ESC case asks
 *     before choosing between the feed peek and the terminal peek.
 * returns:
 *     1 while a replay runs, 0 otherwise.
 * parameters:
 *     None.
 * ####################################################################### */
int macro_replaying (void)
{
	return (replaying);
}
/* #######################################################################
 * int macro_esc_peek (void)
 * purpose:
 *     The replay-side twin of key_scan's ESC-sequence peek: when the
 *     fed ESC is followed by a recorded [ 3 ~ (the DEL key on a
 *     terminfo without the delete-char capability), consume the tail
 *     from the feed and perform the deletion.
 * returns:
 *     1 when the DEL sequence was consumed and deleted; 0 when the
 *     fed ESC is a plain menu key (the caller opens the ESC menu).
 * parameters:
 *     None.
 * notes:
 *     key_scan's own peek reads the TERMINAL, which would swallow
 *     the user's abort keys ahead of the drain - during a replay
 *     the lookahead must read the feed instead. Replays record the
 *     peeked tail explicitly (macro_rec), so the bytes are here.
 * ####################################################################### */
int macro_esc_peek (void)
{
	if (!replaying)
	{
		return (0);
	}
	if (macro_idx + 2 < macro_len
		&& macro_buf[macro_idx] == '['
		&& macro_buf[macro_idx + 1] == '3'
		&& macro_buf[macro_idx + 2] == '~')
	{
		macro_idx += 3;
		del_left ();
		return (1);
	}
	return (0);
}
/* #######################################################################
 * int ts_getkey (WINDOW *w)
 * purpose:
 *     The editor's one input funnel: serve the next macro-feed key
 *     while a replay runs, otherwise read the terminal. Every key
 *     read (key_scan's two sites, wait_key) goes through here, so a
 *     replay feeds all readers - menus and prompts consume their
 *     second keys from the feed exactly as they were recorded.
 * returns:
 *     The key code as curses reports it (ASCII or extended KEY_*).
 * parameters:
 *     WINDOW *w: the window to read from (editwin in key_scan,
 *     promptwin in wait_key) - live reads keep the caller's refresh
 *     semantics.
 * notes:
 *     The pass-boundary bookkeeping (macro_pass_end) lives at the
 *     exhaustion of the feed: a numbered count starts the next pass,
 *     '*' mode runs while text remains after the cursor and no error
 *     fired. Live reads capture into the macro buffer when a
 *     recording runs (macro_rec). The funnel never paints - the
 *     callers' display() owns the screen.
 * ####################################################################### */
int ts_getkey (WINDOW *w)
{
	int	key;

	if (replaying)
	{
		if (macro_idx >= macro_len)		/* The pass is done */
		{
			macro_pass_end ();
		}
		if (replaying)
		{
			return (macro_buf[macro_idx++]);
		}
	}
	key = wgetch (w);
	if (recording)
	{
		macro_rec (key);
	}
	return (key);
}
/* #######################################################################
 * void macro_rec (int key)
 * purpose:
 *     Append one keystroke to the macro buffer while a recording
 *     runs. Called from the funnel for every live read and from
 *     key_scan's ESC-sequence peek for the bytes it consumes (a DEL
 *     key on a kdch1-less terminfo never passes through the funnel).
 * returns:
 *     Nothing.
 * parameters:
 *     int key: the key code to record.
 * notes:
 *     At MACRO_MAX keys the recording stops by itself: the
 *     indicator clears and "warning: macro buffer full " shows on
 *     the prompt line (prompt_key swallows the dismissing
 *     keystroke). A later ^Q M starts a fresh recording.
 * ####################################################################### */
void macro_rec (int key)
{
	if (!recording || macro_len >= MACRO_MAX)
	{
		return;
	}
	macro_buf[macro_len++] = key;
	if (macro_len >= MACRO_MAX)
	{
		recording = FALSE;
		beep ();
		prompt_key ("warning: macro buffer full ");
	}
}
/* #######################################################################
 * void macro_start (int reps, int until)
 * purpose:
 *     Start replaying the macro buffer: reps passes, or (until
 *     nonzero) the '*' mode - repeat until the cursor reaches the
 *     end of the text or a replayed command reports an error.
 * returns:
 *     Nothing.
 * parameters:
 *     int reps: number of passes (ignored in '*' mode).
 *     int until: nonzero = the '*' mode.
 * notes:
 *     The replay feeds one key per read through ts_getkey(); the
 *     user's ESC or ^U aborts (macro_drain). Replays never nest: a
 *     ^V or ^Q E during a recording is refused, and an empty macro
 *     beeps with "warning: no macro defined " instead of starting.
 * ####################################################################### */
void macro_start (int reps, int until)
{
	if (macro_len == 0)
	{
		beep ();
		prompt_key ("warning: no macro defined ");
		return;
	}
	if (recording || replaying)		/* No nesting */
	{
		return;
	}
	macro_reps = reps;
	macro_until = until;
	macro_idx = 0;
	macro_errflag = FALSE;
	replaying = TRUE;
}
/* #######################################################################
 * void macro_record (void)
 * purpose:
 *     The ^Q M record toggle: start capturing live keystrokes into
 *     the macro buffer, or stop and keep the macro for replay.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Stopping pops the toggle's own two keys (the ^Q and the M)
 *     from the buffer tail, so a macro never re-toggles itself.
 *     Lowercase masks to the same menu code, so both spellings are
 *     accepted in the pop test. A full buffer auto-stopped the
 *     recording already (macro_rec); the next toggle starts fresh.
 * ####################################################################### */
void macro_record (void)
{
	if (!recording)
	{
		macro_len = 0;
		recording = TRUE;
		return;
	}
	recording = FALSE;
	if (macro_len >= 2 && macro_buf[macro_len - 2] == CNTRL_Q
		&& (macro_buf[macro_len - 1] == 'M'
			|| macro_buf[macro_len - 1] == 'm'))
	{
		macro_len -= 2;		/* Drop the toggle's own keys */
	}
}
/* #######################################################################
 * void macro_replay (void)
 * purpose:
 *     The ^Q E replay command: prompt for the number of passes and
 *     start the replay. An answer of '*' repeats the macro until
 *     the end of the text or the first replayed error.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     An empty answer (bare RETURN) cancels; any other non-numeric
 *     answer beeps "error: numeral expected", like ^Q I. With no
 *     macro recorded the command warns ("warning: no macro
 *     defined ") without showing the prompt at all. The count read
 *     is passes of the whole macro, not keystrokes.
 * ####################################################################### */
void macro_replay (void)
{
	int	n;

	if (macro_len == 0)			/* Nothing recorded: warn, no prompt */
	{
		beep ();
		prompt_key ("warning: no macro defined ");
		return;
	}
	if (prompt_st (" Macro replay (number, * = until EOF/error): ", "",
		respptr, 7) > 0)
	{
		if (respptr[0] == '*')
		{
			macro_start (0, TRUE);
		}
		else if (sscanf (respptr, "%d", &n) == 1 && n > 0)
		{
			macro_start (n, FALSE);
		}
		else
		{
			val_err ();	/* error: numeral expected */
		}
	}
}
/* #######################################################################
 * int macro_steps (void)
 * purpose:
 *     The number of keys currently in the macro buffer - the info
 *     screen's "Macro steps" field.
 * returns:
 *     The recorded key count.
 * parameters:
 *     None.
 * ####################################################################### */
int macro_steps (void)
{
	return (macro_len);
}
/* #######################################################################
 * static void status_macro (int force)
 * purpose:
 *     Refresh the macro indicator of the status line (at column
 *     COLS - 16): "REC" while a recording runs, "PLY" while a macro
 *     replays, blanks otherwise.
 * returns:
 *     Nothing.
 * parameters:
 *     int force: 1 = redraw even when unchanged (the caller erased
 *     the status line); 0 = skip when the state is unchanged.
 * notes:
 *     Change-tracked like status_linecol(), so the indicator
 *     appears and clears without a full status_line() rebuild: a
 *     replay start/end and the record toggle repaint through
 *     display()'s tracked call.
 *     The paint is VIRTUAL (wnoutrefresh, never stat_print's
 *     wrefresh): leaveok(statuswin) stops curses from tracking the
 *     cursor movement a wrefresh's cell writes cause, so a
 *     wrefresh here would leave the hardware cursor in the status
 *     line - display()'s tail doupdate outputs the cells AND
 *     places the cursor back in the text in one update.
 * ####################################################################### */
static void status_macro (int force)
{
	static int last_state = -1;
	static int last_cols = -1;
	int	state;
	char	*ind;

	if (recording)
	{
		state = 1;
	}
	else if (replaying)
	{
		state = 2;
	}
	else
	{
		state = 0;
	}
	if (!force && state == last_state && COLS == last_cols)
	{
		return;
	}
	last_state = state;
	last_cols = COLS;
	ind = (state == 1) ? "REC" : ((state == 2) ? "PLY" : "   ");
	mvwprintw (statuswin, 0, COLS - 16, "%s", ind);
	wnoutrefresh (statuswin);		/* Virtual: display() places the cursor */
}

/* #######################################################################
 * void out_char (char a)
 * purpose:
 *     Output one character to the edit window, using the block
 *     attribute when the position falls inside the marked block.
 * returns:
 *     Nothing.
 * parameters:
 *     char a: the character to display.
 * notes:
 *     The block test uses gap_beg (the cursor side of the gap) - the
 *     character being painted is the one at the cursor.
 * ####################################################################### */
void out_char (char a)
{
	if ((blk_beg <= gap_beg) && (blk_end > gap_beg))
	{
		/* Must highlight if within block */
		/*	wattron(editwin, BLOCKATTR);*/
		waddch (editwin, (chtype) a | BLOCKATTR);
	}
	else
	{
		/*	wattroff(editwin, BLOCKATTR);*/
		waddch (editwin, a);
	}
}
/* #######################################################################
 * void stat_print (int col, char *st1, char *st2, char *st3)
 * purpose:
 *     Print a fragment into the status line at column "col" without
 *     erasing the rest of it, then refresh.
 * returns:
 *     Nothing.
 * parameters:
 *     int col: 0-based status-line column to start at.
 *     char *st1: the text (a printf format, usually plain text).
 *     char *st2, char *st3: optional printf arguments - pass NULL
 *     when unused (the trailing-NULL convention of this codebase).
 * ####################################################################### */
void stat_print (int col, char *st1, char *st2, char *st3)
{
	mvwprintw (statuswin, 0, col, st1, st2, st3);
	wrefresh (statuswin);
}

/* #######################################################################
 * static void status_linecol (int force)
 * purpose:
 *     Refresh the "L n C n" fragment of the status line (at column
 *     COLS - 50): the cursor line and column, followed by the mode
 *     indicator (INDENT or PASTE, right-aligned in an 8-column
 *     field; ^Q-P toggles). Margin information lives in the ruler's
 *     L/R marks instead.
 * returns:
 *     Nothing.
 * parameters:
 *     int force: 1 = redraw even when nothing changed (the caller
 *     erased the status line); 0 = skip when the position is
 *     unchanged (the flicker/performance fix).
 * notes:
 *     The label buffer holds files with 100000+ lines (sized
 *     accordingly - an older fixed-width version overflowed). The
 *     mode is part of the tracked state, so a ^Q-P toggle repaints
 *     the fragment. The update is a wnoutrefresh: display()
 *     consolidates all windows into one doupdate() so the physical
 *     cursor never hops to this line (the flicker fix).
 * ####################################################################### */
static void status_linecol (int force)
{
	char label_pos[32];
	static int last_x = -1;
	static int last_y = -1;
	static int last_cols = -1;
	static int last_paste = -1;

	if (!force && txt_x == last_x && txt_y == last_y
		&& COLS == last_cols && paste_mode == last_paste)
	{
		return;
	}
	last_x = txt_x;
	last_y = txt_y;
	last_cols = COLS;
	last_paste = paste_mode;
	sprintf (label_pos, "L %-5d C %-5d%s", txt_x, txt_y,
		paste_mode ? "   PASTE" : "  INDENT");
	mvwprintw (statuswin, 0, COLS - 50, "%s", label_pos);
	wnoutrefresh (statuswin);
}

/* #######################################################################
 * void status (int col, char *st1, char *st2, char *st3)
 * purpose:
 *     Clear and redraw the WHOLE status line, then print the given
 *     text at column "col". Used for transient messages like "SUE
 *     loading..." / "writing file ...".
 * returns:
 *     Nothing.
 * parameters:
 *     int col: column for the message.
 *     char *st1: printf-style format (the message).
 *     char *st2, char *st3: printf arguments or NULL.
 * notes:
 *     The line is erased by painting COLS blanks (older curses have
 *     no reliable wclrtoeol on a cleared window), restoring STATATTR.
 * ####################################################################### */
void status (int col, char *st1, char *st2, char *st3)
{
	int colcnt;

	werase (statuswin);
	/* Restore video attributes: */
	for (colcnt = COLS; (colcnt) ; colcnt--)
	{
		waddch (statuswin, ' ');
	}
	stat_print (col, st1, st2, st3);
}
/* #######################################################################
 * void status_line (void)
 * purpose:
 *     Rebuild the standard status line: current file name (shortened
 *     to its basename), "L n C n" cursor position, the MR/INS toggle
 *     indicators when set, and the "^J for help" hint (suppressed
 *     while a help window is open).
 * returns:
 *     Nothing.
 * parameters:
 *     None; reads txtname, txt_x/txt_y, MRflag, insflag, helplines.
 * notes:
 *     Called after every command that changes the cursor or state.
 * ####################################################################### */
void status_line (void)
{
	char	*nameptr;

	/* Show the file name only - strip any directory part (on DOS both
	 * '/' and '\' separate directories). */
	nameptr = strrchr (txtname, '/');
#ifdef DOS
	{
		char	*dosptr = strrchr (txtname, '\\');

		if (dosptr != NULLCHARPTR && dosptr > nameptr)
		{
			nameptr = dosptr;
		}
	}
#endif
	if (nameptr != NULLCHARPTR)
	{
		nameptr++;
	}
	else
	{
		nameptr = txtname;
	}
	status (0, "%s", nameptr, NULL);

	/* Show cursor position */
	status_linecol (1);		/* Forced: status() erased the line */

	/* Show toggle status */
	if (MRflag)
	{
		stat_print (COLS - 20, "MR", NULL, NULL);			/* Margin Release */
	}
	if (insflag)
	{
		stat_print (COLS - 25, "INS", NULL, NULL);		/* INSert status */
	}
	else
	{
		stat_print (COLS - 25, "OVR", NULL, NULL);		/* OVeRwrite status */
	}

	/* Macro indicator: REC / PLY / blanks */
	status_macro (1);

	if (helplines)		/* Don't show redundant msg */
	{
		return;
	}
	else
	{
		stat_print (COLS - 11, "^J for help", NULL, NULL);
	}
}
/* #######################################################################
 * void prompt (int col, char *st1, ...)
 * purpose:
 *     Show a prompt on the prompt line (the same row the edit window
 *     overlaps): copy the edit-window background under it, print the
 *     formatted text in PROMPTATTR and tell curses to repaint the edit
 *     window on the next refresh so the prompt is only an overlay.
 * returns:
 *     Nothing.
 * parameters:
 *     int col: 0-based column for the prompt.
 *     char *st1: printf-style format string.
 *     ...: printf arguments for st1.
 * notes:
 *     Variadic on purpose: several call sites pass int/long printf
 *     arguments. The formatting goes through vsprintf into a local
 *     buffer - keep the format bounded.
 * ####################################################################### */
void prompt (int col, char *st1, ...)
{
	va_list	args;
	char	pbuf[256];

	va_start (args, st1);
	vsprintf (pbuf, st1, args);
	va_end (args);

	wattrset (promptwin, A_NORMAL);
	/* Copy editwin background under the prompt; affects the next overwrite only. */
	overwrite (editwin, promptwin);
	wattrset (promptwin, PROMPTATTR);
	mvwprintw (promptwin, 0, col, "%s", pbuf);
	wclrtoeol (promptwin);
	wrefresh (promptwin);
	/* touchwin() instead of touchline() is needed for DEC */
	touchwin (editwin);			/* Tell curses to redraw */
								/* ..on next 'refresh' call */
}
/* #######################################################################
 * void warning (char *strptr)
 * purpose:
 *     Show a short warning/prompt right-aligned on the prompt line
 *     ("new file", "^K-", "error: block range invalid", ...).
 * returns:
 *     Nothing.
 * parameters:
 *     char *strptr: the message.
 * notes:
 *     Sets warnflag state via the caller (main's loop suppresses the
 *     next repaint so the warning stays readable until any key).
 * ####################################################################### */
void warning (char *strptr)
{
	prompt (COLS - strlen (strptr) - 3, "  %s", strptr, NULL, NULL);
}
/* #######################################################################
 * int prompt_st (char *st1, char *st2, char *inputst, int inlen)
 * purpose:
 *     The full-screen string input line: prompt, then edit a string
 *     with backspace delete, ^P to enter literal control codes and ^U
 *     (or ESC) to abort. Control characters are displayed as
 *     underlined "@letter".
 * returns:
 *     The number of characters stored, or -1 when the user aborted.
 * parameters:
 *     char *st1: prompt format string (printed via prompt()).
 *     char *st2: its printf argument (or NULL).
 *     char *inputst: the caller's buffer to fill (NUL-terminated).
 *     int inlen: capacity of inputst.
 * notes:
 *     A NUL byte cannot be entered (rejected with a beep); keys above
 *     255 (F-keys etc.) are ignored. Restores the status line and the
 *     prompt attributes before returning.
 * ####################################################################### */
int prompt_st (char *st1, char *st2, char *inputst, int inlen)
{
	int		scresult;
	int		abortflag;
	int		keyin;
	int		cury, curx;
	char	editing;

	wattron (statuswin, A_BOLD);
	status (0, "BS or DEL erase, ^P enters control codes", NULL, NULL);
	stat_print (COLS - 12, "^U to abort", NULL, NULL);
	wattrset (statuswin, A_NORMAL);	/* The status line is plain */

	prompt (0, st1, st2, NULL, NULL);			/* Prompt user */
	wattrset (promptwin, 0);			/* Don't hilite user text */
	editing   = 1;
	scresult  = 0;
	abortflag = 0;

	while (editing)
	{
		keyin = wait_key ();
		switch (keyin)
		{
		case KEY_ENTER:
		case '\r':
			editing = 0;
			break;

		case KEY_DC:
		case KEY_BACKSPACE:
		case BS:
		case DEL:
			if (scresult)
			{
				scresult--;
				getyx (promptwin, cury, curx);
				curx--;
				mvwdelch (promptwin, cury, curx);
			}
			break;

		case CNTRL_U:
		case ESC:
			editing = 0;
			scresult = 0;
			abortflag = 1;
			break;

		case CNTRL_P:			/* Allows ESC, ^M, ^U, ^P */
			if (scresult >= inlen)
			{
				beep ();		/* Buffer overflow error */
				sleep (1);  	/* For slow terminals */
				break;
			}
			keyin = (wait_key () & 0x1F);		/* Xlate to ctl-code */
			/* FALLTHRU */
		default:
			if (keyin > 255)	/* Unhandled extended key (F-Keys etc.) */
			{
				beep ();
				break;
			}
			if (scresult >= inlen)
			{
				beep ();
				sleep (1);
				break;
			}
			if (keyin == 0)	/* Not compatible with */
			{
				beep ();			/* standard C functions */
				break;
			}
			if (iscntrl (keyin))
			{
				wattron (promptwin, A_UNDERLINE);
				waddch (promptwin, (chtype) keyin | '@');
				wattroff (promptwin, A_UNDERLINE);
			}
			else
			{
				waddch (promptwin, (chtype) keyin);
			}
			*(inputst + scresult++) = keyin;
			break;
		}
		/* Needed for earlier curses releases: */
		wrefresh (promptwin);
	}
	*(inputst + scresult) = '\0';	/* Terminator */
	wattrset (promptwin, A_BOLD);	/* Restore hilite */
	status_line ();					/* Restore status line */
	if (abortflag)
	{
		return (-1);
	}
	else
	{
		return scresult;				/* No. chars stored */
	}
}
/* #######################################################################
 * int prompt_key (char *strptr)
 * purpose:
 *     Show a warning-style prompt and wait for ONE keystroke. Used by
 *     all the beep-and-message error helpers and the Y/N questions.
 * returns:
 *     The keystroke (0 for unhandled extended keys, with a beep).
 * parameters:
 *     char *strptr: the prompt text (shown via warning()).
 * ####################################################################### */
int prompt_key (char *strptr)
{
	int keyin;

	warning (strptr);	/* Show prompt at right edge */
	/* The wording scheme doubles as the replay-error test: a
	 * message with the "error:"/"warning:" prefix sets the macro
	 * error flag, so a '*' replay stops after the pass. Y/N
	 * questions carry no prefix and never trip it. */
	if (strncmp (strptr, "error:", 6) == 0
		|| strncmp (strptr, "warning:", 8) == 0)
	{
		macro_errflag = TRUE;
	}
	keyin = wait_key ();
	if (keyin > 255)	/* Unhandled extended key (F-Keys etc.) */
	{
		beep ();
		return (0);
	}
	return (keyin);
}

/* #######################################################################
 * static char * dsp_line (char *line, int row)
 * purpose:
 *     Paint ONE text line on screen row "row" starting from buffer
 *     position "line": expand TABs to tab stops, render control
 *     characters as underlined "@letter" when cntlflag is set, apply
 *     the BLOCKATTR highlight inside the marked block, stop at the
 *     newline or the right margin, and mark hard-carriage lines with
 *     a '<' flag at the right edge.
 * returns:
 *     Pointer to the first character AFTER the newline (the start of
 *     the next line to paint).
 * parameters:
 *     char *line: first character of the line to display.
 *     int row: 1-based screen row to paint on.
 * notes:
 *     Skips the gap transparently while walking. The hard-CR flag is
 *     only shown when cntlflag is set and disp_mode requests it
 *     (disp_mode > dtoeol). The goto dsp_exit handles the right-margin
 *     early stop; the scan stops at the newline reached.
 * ####################################################################### */
static char * dsp_line (char *line, int row)
/* line: Pointer to first character to display; row: Screen X position */
{
	int		i;			/* Column counter */
	int		ii;			/* Tab column counter */
	int		tmp;
	int		j;
	chtype	attributes = 0;
	char	hardflag;	/* Hard CR flag */

	i = column (line);	/* Present column no */
	wmove (editwin, row - 1, i > scr_ybeg ? i - scr_ybeg : 0);
	wclrtoeol (editwin);

	/* Start highlight at start of each line */
	if ((line >= blk_beg) && (line <= blk_end))
	{
		attributes = BLOCKATTR;
		/*wattron(editwin, A_BOLD);*/
	}

	ii = 0;
	hardflag = FALSE;
	while (*line != '\n')
	{
		/* Skip the gap BEFORE reading the byte: a walk that starts
		 * inside the gap (a line whose bytes sit after the gap,
		 * e.g. the marker row) must not render the gap's stale
		 * bytes - jump to gap_end first, then draw. The test is
		 * STRICT: gap_beg itself is the last real text byte and
		 * must be drawn (a `>=` here swallowed the character at
		 * gap_beg - "tes[EOF]" while typing "test"). */
		if ((line > gap_beg) && (line < gap_end))
		{
			line = gap_end;
		}
		i += ii;		/* Need to look at previous char */
		switch (*line)
		{
		case '\t':
			tmp = ' ';
			ii = tabdef - (i-1) % tabdef;
			break;
		default:
			tmp = *line;
			if (isprint (*line) || (cntlflag))
			{
				ii = 1;
			}
			else
			{
				ii = 0;
			}
			break;
		}
		if (line == blk_beg)
		{
			/*wattron(editwin, A_BOLD);*/
			attributes = BLOCKATTR;
		}
		if (line >= txt_end)
		{
			/* The [EOF] marker draws bold - it is furniture,
			 * not user text (the block can never reach here:
			 * blk_clamp bounds it to txt_end - 1). */
			attributes = EOF_VIDEO;
		}
		for (j = i; j < i+ii; j++)	/* Display char. or TAB */
		{
			if (j >= scr_ybeg)		/* if not scrolled right */
			{
				if (isprint (tmp))
				{
					waddch (editwin, (chtype) tmp | attributes);
				}
				else if (cntlflag)	/* User toggle */
				/* Display control chars, DEL as underlined CAPS */
				{
					/*wattron(editwin, A_UNDERLINE);*/
					waddch (editwin, (chtype) tmp | '@' | CNTLATTR);
					/*wattroff(editwin, A_UNDERLINE);*/
				}
				if (j >= scr_yend)
				{
					/*wattroff(editwin, A_BOLD);*/
					attributes = 0;
					line = (next_line (line)); /* Quit @ RM */
					goto dsp_exit;
				}
			}
		}
		if (line == blk_end)
		{
			attributes = 0;
			/*wattroff(editwin, A_BOLD);*/
		}
		if ((line >= gap_beg) && (line < gap_end))
		{
			line = gap_end;
		}
		else
		{
			line++;
		}
	}
	/* Newline reached */ 

	/*wattroff(editwin, A_BOLD);*/ 		/* End highlight at end of line */

	if ((line >= gap_beg) && (line < gap_end))
	{
		line = gap_end;
	}
	else
	{
		line++;
	}

	if (line == txt_beg)
	{
		hardflag = TRUE;
	}
	else if (line == gap_end)
	{
		hardflag = (*(gap_beg - 1) != ' ');
	}
	else if (line == gap_end + 1)
	{
		hardflag = (*gap_beg != ' ');
	}
	else
	{
		hardflag = (*(line - 2) != ' ');
	}

	dsp_exit:
	if ((hardflag) && (disp_mode > dtoeol) && (cntlflag))
	{
		/* If displaying ^chars */
		/*wattron(editwin, FLAGATTR);*/
		/* Hard CR indicator */
		mvwaddch (editwin, row - 1, COLS - 1, (chtype) '<' | FLAGATTR);
		/*wattroff(editwin, FLAGATTR);*/
	}
	return (line);
}
/* #######################################################################
 * static void disp_page (int x_top, int x_bot)
 * purpose:
 *     Repaint the text lines from row x_top through row x_bot: locate
 *     the buffer position of x_top with new_line() (skipping the
 *     "[EOF]" marker if the scan lands on it), then walk dsp_line()
 *     down the screen.
 * returns:
 *     Nothing.
 * parameters:
 *     int x_top, int x_bot: first and last absolute text rows
 *     (1-based) to repaint.
 * notes:
 *     Refreshes the edit window once at the end.
 * ####################################################################### */
static void disp_page (int x_top, int x_bot)
{
	char	*line;
	int	i;

	/* Set pointer to first line */

	if (new_line (x_top - txt_x) < (x_top - txt_x))	/* at [EOF] marker? */
	{
		line = txt_ptr + 5;			/* Skip past if so */
	}
	else
	{
		line = txt_ptr;
	}

	x_top = x_top - scr_xbeg + 1;	/* Relative to top of page */
	x_bot = x_bot - scr_xbeg + 1;	/*    "      "  "    "  */

	for (i = x_top; i <= x_bot; i++)
	{
		line = dsp_line (line, i);
	}
	wnoutrefresh (editwin);
}
/* #######################################################################
 * static void ruler_paint (void)
 * purpose:
 *     Paint the tab ruler on screen row 1, WordStar style: a dash in
 *     every column, '|' at the first column AFTER each tab stop and a
 *     'V' at the cursor's column, plus the margin marks: 'L' at the
 *     left margin (lt_marg, fixed at compile time) and 'R' at the
 *     right margin (rt_marg, only when a margin is set). The mark
 *     precedence: V > R > L > | > '-'. Tab stops are where a TAB
 *     lands the cursor: columns tabdef + 1, 2 * tabdef + 1, ... (so
 *     with tab 8 the ruler starts with 8 dashes, then 7 between the
 *     bars - the bar can never be the first character of the ruler).
 *     Tab stops past the right margin are not drawn, and the ruler
 *     ENDS at the R mark - nothing is drawn beyond it (the whole
 *     ruler row is blank when the view is scrolled fully past the
 *     margin) - EXCEPT the V: the cursor indicator is always shown
 *     when the cursor is within the visible columns, alone on the
 *     blank stretch past the R mark when the cursor is beyond it.
 *     Shows the VISIBLE columns (starting at scr_ybeg), so
 *     the tab stops stay at their true positions under horizontal
 *     scrolling. The ruler draws in REVERSE video (A_REVERSE for
 *     the characters; the cleared blank stretch past the R mark
 *     stays plain - wclrtoeol fills with the window background,
 *     not the current attribute).
 * returns:
 *     Nothing.
 * parameters:
 *     None; reads scr_ybeg, tabdef, txt_y, lt_marg, rt_marg (and
 *     COLS).
 * notes:
 *     Repaints only when one of its inputs changed since the last
 *     paint - the ruler is skipped entirely on pure vertical moves
 *     of the edit screen. When lt_marg ever becomes runtime-
 *     settable, its setter must add it to the change tracking.
 * ####################################################################### */
static void ruler_paint (void)
{
	static int last_y = -1;
	static int last_beg = -1;
	static int last_tab = -1;
	static int last_cols = -1;
	static int last_marg = -1;
	int c;

	if (txt_y == last_y && scr_ybeg == last_beg &&
		tabdef == last_tab && COLS == last_cols &&
		rt_marg == last_marg)
	{
		return;
	}
	last_y = txt_y;
	last_beg = scr_ybeg;
	last_tab = tabdef;
	last_cols = COLS;
	last_marg = rt_marg;

	wattrset (rulerwin, A_REVERSE);	/* The ruler draws in reverse video */
	wmove (rulerwin, 0, 0);
	wclrtoeol (rulerwin);
	/* The ruler ends at the R mark: with a right margin set, nothing
	 * is drawn beyond it (WordStar style). */
	for (c = 0; c < COLS && (rt_marg == 0 || scr_ybeg + c <= rt_marg); c++)
	{
		int	tc;				/* The text column shown here */
		char ch;

		tc = scr_ybeg + c;
		if (tc == txt_y)
		{
			ch = 'V';		/* The cursor position indicator */
		}
		else if (rt_marg > 0 && tc == rt_marg)
		{
			ch = 'R';		/* The right margin mark */
		}
		else if (tc == lt_marg)
		{
			ch = 'L';		/* The left margin mark */
		}
		else if (tc > 1 && (tc - 1) % tabdef == 0)
		{
			ch = '|';		/* First column after a tab stop */
		}
		else
		{
			ch = '-';		/* Ruler fill */
		}
		waddch (rulerwin, (chtype) ch);
	}
	/* The V is the one character exempt from the extent: when the
	 * cursor is past the R mark (an overflowed word, margin
	 * release, loaded long lines), it is drawn alone on the blank
	 * stretch - the user keeps a guide. */
	if (rt_marg > 0 && txt_y > rt_marg &&
		txt_y >= scr_ybeg && txt_y - scr_ybeg < COLS)
	{
		wmove (rulerwin, 0, txt_y - scr_ybeg);
		waddch (rulerwin, (chtype) 'V');
	}
	wattrset (rulerwin, A_NORMAL);
	wnoutrefresh (rulerwin);
}
/* #######################################################################
 * void display (void)
 * purpose:
 *     The global screen update, called from the main loop. Reads
 *     disp_mode (the ORDERED repaint request set by the last command)
 *     and adjusts the scroll position first: re-center the window when
 *     the cursor left the visible rows/columns, possibly downgrading
 *     a full repaint to a one-line scroll. Then performs the cheapest
 *     repaint that satisfies the request: single line, end-of-line,
 *     line insert/delete, scroll, or full page. The curses hardware
 *     line-ops are disabled (they desync the display at the marker
 *     boundary - the decisions log), so the insert/delete and scroll
 *     modes repaint the affected rows instead. Ends by updating the
 *     status line and restoring the cursor.
 * returns:
 *     Nothing.
 * parameters:
 *     None; everything comes from disp_mode/txt_x/txt_y and the
 *     scr_* window limits.
 * notes:
 *     The disp_mode enum is ORDINAL on purpose: "disp_mode > dtoeol"
 *     means "this command changed enough state to need the hard-CR
 *     flags repainted". Hardware scrolling (idlok) is enabled for the
 *     incremental modes and disabled for full pages - an old curses
 *     bug; ncurses' doupdate scroll optimization may still hardware-
 *     scroll an incremental diff.
 * ####################################################################### */
void display (void)
{
	scr_xend = scr_xbeg + editlines - 1;
	scr_yend = scr_ybeg + COLS  - 1;

	/* New screen limits */
	if ((disp_mode == dpages) &&	/* Force 1/2 screen scroll (for search) */
		(txt_x < (scr_xbeg) || txt_x > (scr_xend)))
	{
		scr_xbeg = txt_x <= (editlines)/2 ? 1 : txt_x - (editlines)/2;
		scr_xend = scr_xbeg + editlines - 1;
	}
	else if (txt_x < scr_xbeg)		/* Cursor past top of screen? */
	{
		if (scr_xbeg == txt_x + 1)	/* 1 line? */
		{
			disp_mode = dscrldn;	/* Scroll down */
		}
		else
		{
			disp_mode = dpage;
		}
		scr_xbeg = txt_x;
		scr_xend = scr_xbeg + editlines - 1;
	}
	else if (txt_x > scr_xend)		/* Cursor past end of screen? */
	{
		disp_mode = dpage;
		scr_xend = txt_x;
		scr_xbeg = scr_xend - editlines + 1;
	}

	if (txt_y < scr_ybeg)			/* Cursor to left of screen? */
	{
		scr_ybeg = txt_y - (txt_y-1) % (COLS/2);
		disp_mode = dpage;
	}
	else if (txt_y > scr_yend)		/* Cursor to right of screen? */
	{
		scr_ybeg = txt_y - COLS/2 - (txt_y-1) % (COLS/2);
		disp_mode = dpage;
	}
	scr_yend = scr_ybeg + COLS - 1;

	idlok (editwin, TRUE);	/* Default: allow hardware scrolling */

	switch (disp_mode)
	{
	case dtoeol:			/* Display to end of line */
	case dtoeolhc:			/* Same, but flags redisplay of "<" */
		/* The LAST text line has no '\n' before txt_end: a walk
		 * from the cursor there crosses the [EOF] marker, and
		 * successive renders (the cursor ping-ponging between
		 * the clamped line end and column 1 - a macro's ^Q S +
		 * Down, say) each clear from a different column, leaving
		 * stale cells and replicated [EOF]s behind. Render such
		 * lines from the line start: the clear and the draw
		 * cover the whole row. */
		{
			char	*p;

			p = gap_end;
			while (p < txt_end && *p != '\n')
			{
				p++;
			}
			if (p >= txt_end)
			{
				dsp_line (start_line (gap_end), txt_x - scr_xbeg + 1);
			}
			else
			{
				dsp_line (gap_end, txt_x - scr_xbeg + 1);
			}
		}
		break;

	case dtoeos:			/* Delete line or redisplay from line down */
		wmove (editwin, txt_x - scr_xbeg, 0);
#ifdef DOS
		wdeleteln (editwin);	/* PDCurses: a reliable VGA shift -
				 * at the cursor's own row (the deleted
				 * line's row); the shift IS the update */
#else
		/* The ncurses hardware delete desyncs the display at the
		 * marker boundary: repaint the rows below instead. */
		disp_page (txt_x, scr_xend);
#endif
		break;

	case dinsln:  			/* Insert new line or redisplay from ln. above */
		wmove (editwin, txt_x - scr_xbeg, 0);
#ifdef DOS
		winsertln (editwin);	/* PDCurses: a reliable VGA shift -
				 * the rows below the new line move
				 * physically (the ncurses desync does
				 * not exist on this backend) */
#endif
		{
			char	*p;		/* The new line's first character */
			char	*above;		/* The line above's last char + 1 */

			p = start_line (gap_end);
			if (txt_x > scr_xbeg)	/* Nothing above at row 0 */
			{
				/* The char before the new line's start is
				 * the inserted newline - unless the
				 * cursor sits at the new line's start
				 * (then the free gap is between them
				 * and the inserted newline is gap_beg;
				 * p - 1 would walk the free gap). */
				above = (p == gap_end) ? gap_beg : p - 1;
				dsp_line (start_line (above), txt_x - scr_xbeg);
			}
			dsp_line (p, txt_x - scr_xbeg + 1);
		}
#ifndef DOS
		/* The hardware insert-line is disabled (it desyncs the
		 * display at the marker boundary), so the rows BELOW the
		 * new line no longer shift physically: repaint the tail.
		 * Appending at the buffer end leaves this loop empty. */
		disp_page (txt_x + 1, scr_xend);
		wnoutrefresh (editwin);
#endif
		break;

	case dpage:					/* Display new page */
	case dpages:				/* Same, but flags 1/2 screen scroll */
		idlok (editwin, FALSE);	/* Curses bug: hardware codes bad here */
		disp_page (scr_xbeg, scr_xend);
		break;

	case dscrlup:				/* Scroll up */
		wmove (editwin, 0, 0);
#ifdef DOS
		wdeleteln (editwin);	/* PDCurses: a reliable VGA shift */
#else
		disp_page (scr_xbeg, scr_xend);	/* No hw shift: repaint all */
#endif
		break;

	case dscrldn:				/* Scroll down */
		wmove (editwin, 0, 0);
#ifdef DOS
		winsertln (editwin);	/* PDCurses: a reliable VGA shift */
#else
		disp_page (scr_xbeg, scr_xend);	/* No hw shift: repaint all */
#endif
		break;

	case dnothing:
		break;
	}
	idlok (editwin, FALSE);		/* Disable hardware scrolling for help, etc.*/

	/* Hide the terminal cursor while the status, ruler and text
	 * cells are updated: the hardware cursor travels to every
	 * written cell and would be visible in the status line
	 * (the flicker). Shown again at the end, placed by the edit
	 * window's refresh. On terminals without cursor hiding
	 * (civis) curs_set() fails and is ignored - there the
	 * hardware limitation remains. */
	curs_set (0);

	/* update cursor position in status line */
	status_linecol (0);

	/* keep the macro indicator in sync (REC / PLY) */
	status_macro (0);

	/* keep the tab ruler in sync (row 1) */
	ruler_paint ();

	/* Restore cursor */
	wmove (editwin, txt_x - scr_xbeg, txt_y - scr_ybeg);
	/* One physical update for all windows; the edit window is
	 * refreshed last, so the terminal cursor ends in the text -
	 * the status and ruler refreshes never move it (no flicker). */
	wnoutrefresh (editwin);
	doupdate ();

	curs_set (1);
}

/* ================= HELP SCREEN DEFINITIONS & ROUTINES ================== */

/* The help screens' geometry: a fixed HELPWIDTH x HELP_ROWS block,
 * horizontally centered (the screens are authored for 80 columns
 * in the docs/help text files; regenerate the tables below with
 * sh docs/help/regen.sh). */
#define HELPWIDTH 80
#define HELP_ROWS 12

/* === HELP TABLES: generated from the docs/help text files === */
#define CP0 "                                   MAIN HELP"
#define CP1 ""
#define CP2 "     CURSOR             SCROLL              ERASE               MISC"
#define CP3 "  `^E` up              `^W` up               `^G` char right       `^N` ins. line"
#define CP4 "  `^X` down            `^Z` down         `BS,DEL` char left        `^L` find/rep. next"
#define CP5 "  `^S` left            `^R` up screen        `^T` word             `^B` reformat"
#define CP6 "  `^D` right           `^C` down screen      `^Y` line             `^P` ins. symbol"
#define CP7 "  `^A` word left                           `^U` unerase          `^^` change case"
#define CP8 "  `^F` word right                                                  `^V` replay macro"
#define CP9 ""
#define CP10 "     For further help, press K for block/file, Q for quick, O for onscreen."
#define CP11 ""
#define CQ0 "                                QUICK MENU HELP"
#define CQ1 "                                "
#define CQ2 "     CURSOR             SEARCHING           MODE                ERASE"
#define CQ3 " `^QS` start of line  `^QF` find            `^QP` paste/indent    `^QY` line"
#define CQ4 " `^QD` end of line    `^QA` replace         `^QV` ins./overwr."
#define CQ5 " `^QR` beg. of doc"
#define CQ6 " `^QC` end of doc       MACRO"
#define CQ7 " `^QI` line number    `^QM` record"
#define CQ8 "                      `^QE` replay macro"
#define CQ9 ""
#define CQ10 ""
#define CQ11 ""
#define CB0 "                              BLOCK/FILE MENU HELP"
#define CB1 ""
#define CB2 "     SAVE               BLOCK               FILE                MISC"
#define CB3 " `^KS` save, resume   `^KB` mark begin      `^KF` file mode       `^K!` shell execute"
#define CB4 " `^KX` save, exit     `^KK` mark end        `^KL` load new"
#define CB5 " `^KD` save, load     `^KC` copy            `^KN` change name"
#define CB6 " `^KQ` quit           `^KV` move            `^KI` information"
#define CB7 "                    `^KH` hide"
#define CB8 "                    `^KY` erase"
#define CB9 "                    `^KR` read from file"
#define CB10 "                    `^KW` write to file"
#define CB11 ""
#define CO0 "                               ONSCREEN MENU HELP"
#define CO1 ""
#define CO2 "     MARGINS/TAB        DISPLAY"
#define CO3 " `^OT` tab width      `^OD` show symbols"
#define CO4 " `^OR` right margin   `^OL` refresh"
#define CO5 " `^OX` margin release"
#define CO6 ""
#define CO7 ""
#define CO8 ""
#define CO9 ""
#define CO10 ""
#define CO11 ""
/* === END HELP TABLES === */

static char *cp_tab[HELP_ROWS] = { CP0, CP1, CP2, CP3, CP4, CP5, CP6,
	CP7, CP8, CP9, CP10, CP11 };
static char *cq_tab[HELP_ROWS] = { CQ0, CQ1, CQ2, CQ3, CQ4, CQ5, CQ6,
	CQ7, CQ8, CQ9, CQ10, CQ11 };
static char *cb_tab[HELP_ROWS] = { CB0, CB1, CB2, CB3, CB4, CB5, CB6,
	CB7, CB8, CB9, CB10, CB11 };
static char *co_tab[HELP_ROWS] = { CO0, CO1, CO2, CO3, CO4, CO5, CO6,
	CO7, CO8, CO9, CO10, CO11 };

/* #######################################################################
 * void xw_printw (WINDOW *xwindow, char *string1, ...)
 * purpose:
 *     printf-style output to a curses window with inline highlighting:
 *     sections enclosed in backquotes (`like this`) are printed in
 *     FLAGATTR | A_BOLD - the help screens mark their command keys
 *     that way.
 * returns:
 *     Nothing.
 * parameters:
 *     WINDOW *xwindow: the curses window to print into.
 *     char *string1: printf-style format string.
 *     ...: printf arguments for string1.
 * notes:
 *     Variadic (help texts substitute numbers). Formats via vsprintf
 *     into a local buffer sized from TXTNAME_SIZE - keep formats
 *     bounded. Leaves the window attributes at A_NORMAL.
 * ####################################################################### */
void xw_printw (WINDOW *xwindow, char *string1, ...)
{
	va_list	args;
	int		On = 0;
	char	strbuf[TXTNAME_SIZE + 128];
	char	*xstring = strbuf;

	va_start (args, string1);
	vsprintf (xstring, string1, args);
	va_end (args);
	for ( ; *xstring ; xstring++)
	{
		if (*xstring == '`')
		{
			if (On)
			{
				wattrset (xwindow, A_NORMAL);
				On = 0;
			}
			else
			/* Note: A_BOLD needed for b/w systems: */
			{
				wattrset (xwindow, FLAGATTR | A_BOLD);
				On = 1;
			}
		}
		else
		{
			waddch (xwindow, *xstring);
		}
	}

	wattrset (xwindow, A_NORMAL);
}
/* #######################################################################
 * static void help_line (WINDOW *hwindow, int row, char *hline)
 * purpose:
 *     Paint one help-screen line AS-IS at the help block's origin:
 *     the lines are hand-aligned in the docs/help text sources
 *     (leading spaces are part of the design) and must not be
 *     re-centered. The block is HELPWIDTH wide, centered in the
 *     terminal; the backquote markup inside hline renders bold via
 *     xw_printw.
 * returns:
 *     Nothing.
 * parameters:
 *     WINDOW *hwindow: the window to paint into.
 *     int row: 0-based row in that window.
 *     char *hline: the text (NULL is ignored).
 * notes:
 *     No per-row clear: the timed overlay werases the whole window
 *     before the table paints, and the dead helpwin path repaints
 *     the identical block.
 * ####################################################################### */
static void help_line (WINDOW *hwindow, int row, char *hline)
{
	int	off;

	if (hline == NULL)
	{
		return;
	}
	off = COLS > HELPWIDTH ? (COLS - HELPWIDTH) / 2 : 0;
	wmove (hwindow, row, off);
	xw_printw (hwindow, hline, NULL, NULL, NULL);
}
/* #######################################################################
 * void do_help (enum helptype helprequest, WINDOW *hwindow)
 * purpose:
 *     Paint one of the help screens (primary menu, ^Q quick, ^K block,
 *     ^O onscreen) - the seven-line texts are #defined above, command
 *     keys highlighted through xw_printw's backquote mechanism. A
 *     separator line (underline or horizontal rule) closes the screen.
 * returns:
 *     Nothing.
 * parameters:
 *     enum helptype helprequest: which screen (PRIMARY/QUICK/BLOCK/
 *     ONSCREEN).
 *     WINDOW *hwindow: the window to paint into (helpwin for the
 *     persistent top help, editwin for the timed menus).
 * notes:
 *     The tables are generated from the docs/help text files (12
 *     rows each, authored for 80 columns); each row paints as-is
 *     at the centered HELPWIDTH block origin. On the persistent
 *     helpwin the separator follows helplines; the alarm() timeout of
 *     the timed menus re-enters this via the alarm_*_hlp trampolines.
 *     The timed overlay erases the whole window first: while a help
 *     screen is up, no text shows below it - the text returns via
 *     display() when the screen closes.
 * ####################################################################### */
void do_help (enum helptype helprequest, WINDOW *hwindow)
{
	chtype	ULchar = ACS_HLINE;	/* From curses.h */
	int		i;
	char	**tab;

	switch (helprequest)
	{
	case PRIMARY:
		tab = cp_tab;
		break;
	case QUICK:
		tab = cq_tab;
		break;
	case BLOCK:
		tab = cb_tab;
		break;
	case ONSCREEN:
		tab = co_tab;
		break;
	default:
		warning ("error: internal error ");
		return;
		/*NOTREACHED*/
		break;
	}
	if (hwindow == helpwin)
	{
		touchwin (hwindow);
	}
	else
	{
		werase (hwindow);	/* The overlay hides ALL text */
	}

	for (i = 0; i < HELP_ROWS; i++)
	{
		help_line (hwindow, i, tab[i]);
	}

	helpstate = helprequest;	/* Global flag */

	if (hwindow == helpwin)
	{
		wmove (hwindow, helplines - 1, 0);
		wattron (hwindow, STATATTR);
		if (STATATTR == A_UNDERLINE)
		{
			ULchar = ' ';
		}
		for (i = 0; i < COLS ; i++)
		{
			waddch (hwindow, ULchar);	/* Underline screen width */
		}
		wattroff (hwindow, STATATTR);
		wrefresh (hwindow);
	}
}
