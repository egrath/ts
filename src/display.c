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
	ts_beep ();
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
	ts_beep ();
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
		ts_beep ();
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
	ts_beep ();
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
	ts_beep ();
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
		ts_attr_set (TS_WIN_PROMPT, PROMPT_VIDEO);
		ts_addch (TS_WIN_PROMPT, c);
		ts_refresh (TS_WIN_PROMPT);
	}
	return (c);
}
/* The resize-owed mark: wait_key() swallows a TS_KEY_RESIZE that
 * lands during an overlay read (help, the menus, the prompts) - the
 * overlay must get a real key - and display() applies it at the head
 * of its next cycle. */
static int resize_owed = 0;

/* #######################################################################
 * int wait_key (void)
 * purpose:
 *     Await one keystroke, reading from the prompt window.
 * returns:
 *     The key code as the backend reports it (ASCII or TS_KEY_*).
 * parameters:
 *     None.
 * notes:
 *     The two-key menus (^Q/^K/^O) take their second key here so the
 *     help-window repaint does not steal focus. The read itself goes
 *     through the ts_getkey() funnel - during a replay the macro
 *     feed is served before the terminal is touched. The ungetch
 *     pushback (key_scan's ESC peek) is served inside the backend.
 * ####################################################################### */
int wait_key (void)
{
	int	k;

	do
	{
		k = ts_getkey (TS_WIN_PROMPT);
		if (k == TS_KEY_RESIZE)
		{
			/* A resize landed while an overlay read was
			 * pending: mark it owed and keep reading - the
			 * overlay gets a real key, and the next
			 * display() applies the resize. Swallowing it
			 * as the overlay's "any key" would lose the
			 * event (the stale windows would survive until
			 * another resize). */
			resize_owed = 1;
		}
	} while (k == TS_KEY_RESIZE);
	return (k);
}

/* #######################################################################
 * void resize_apply (void)
 * purpose:
 *     Apply a terminal resize: the backend re-reads the size and
 *     rebuilds its windows (ts_term_resize), and the tracked
 *     painters are invalidated (a height-only resize changes none of
 *     their inputs, and the fresh windows are blank). display()'s
 *     head recomputes the view window from the fresh editlines/
 *     TS_COLS and re-centers a cursor that fell outside.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Called from key_scan's TS_KEY_RESIZE case (with repaint(),
 *     live) and from display()'s head when resize_owed is set (the
 *     deferred overlay case).
 * ####################################################################### */
void resize_apply (void)
{
	ts_term_resize ();
	display_invalidate ();
}

/* The change trackers' stale mark: when the backend re-enters behind
 * the core's back (the shell escape's ts_term_recover creates FRESH,
 * blank displays), the tracked painters still remember the pre-spawn
 * paint and would skip. display_invalidate() marks them stale; the
 * next display() cycle repaints the ruler and the status fragments
 * whatever the buffer says, then clears the mark here. */
static int display_stale = 0;

/* #######################################################################
 * void display_invalidate (void)
 * purpose:
 *     Force one full repaint of the change-tracked screen parts
 *     (the tab ruler, the L/C position fragment and the macro
 *     indicator): the next display() cycle paints them regardless
 *     of the tracked state, then the tracking resumes.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Called when the displays were replaced behind the tracking's
 *     back - the shell escape's backend re-entry leaves fresh blank
 *     displays while the trackers still say "already painted". The
 *     edit text needs no invalidation: its repaints are untracked
 *     (disp_mode), and the caller paints the full status line
 *     itself.
 * ####################################################################### */
void display_invalidate (void)
{
	display_stale = 1;
}
/* #######################################################################
 * static void status_macro (int force)
 * purpose:
 *     Refresh the macro indicator of the status line (at column
 *     TS_COLS - 16): "REC" while a recording runs, "PLY" while a macro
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

	state = macro_state ();
	if (!force && !display_stale && state == last_state
		&& TS_COLS == last_cols)
	{
		return;
	}
	last_state = state;
	last_cols = TS_COLS;
	ind = (state == 1) ? "REC" : ((state == 2) ? "PLY" : "   ");
	ts_attr_set (TS_WIN_STATUS, TS_ATTR_NORMAL);
	ts_set_cursor (TS_WIN_STATUS, 0, TS_COLS - 16);
	ts_addstr (TS_WIN_STATUS, ind);
	ts_update (TS_WIN_STATUS);		/* Virtual: display() places the cursor */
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
		ts_put_cell (TS_WIN_EDIT, a, BLOCK_VIDEO);
	}
	else
	{
		ts_addch (TS_WIN_EDIT, a);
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
	char	buf[TXTNAME_SIZE + 128];

	sprintf (buf, st1, st2, st3);
	ts_set_cursor (TS_WIN_STATUS, 0, col);
	ts_addstr (TS_WIN_STATUS, buf);
	ts_refresh (TS_WIN_STATUS);
}

/* #######################################################################
 * static void status_linecol (int force)
 * purpose:
 *     Refresh the "L n C n" fragment of the status line (at column
 *     TS_COLS - 50): the cursor line and column, followed by the mode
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

	if (!force && !display_stale && txt_x == last_x && txt_y == last_y
		&& TS_COLS == last_cols && paste_mode == last_paste)
	{
		return;
	}
	last_x = txt_x;
	last_y = txt_y;
	last_cols = TS_COLS;
	last_paste = paste_mode;
	sprintf (label_pos, "L %-5d C %-5d%s", txt_x, txt_y,
		paste_mode ? "   PASTE" : "  INDENT");
	ts_attr_set (TS_WIN_STATUS, TS_ATTR_NORMAL);
	ts_set_cursor (TS_WIN_STATUS, 0, TS_COLS - 50);
	ts_addstr (TS_WIN_STATUS, label_pos);
	ts_update (TS_WIN_STATUS);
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
 *     The line is erased by painting TS_COLS blanks (older curses have
 *     no reliable wclrtoeol on a cleared window), restoring STATATTR.
 * ####################################################################### */
void status (int col, char *st1, char *st2, char *st3)
{
	int colcnt;

	ts_erase (TS_WIN_STATUS);
	/* Paint blanks: older curses have no reliable clrtoeol on a
	 * cleared window. */
	for (colcnt = TS_COLS; (colcnt) ; colcnt--)
	{
		ts_addch (TS_WIN_STATUS, ' ');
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
		stat_print (TS_COLS - 20, "MR", NULL, NULL);			/* Margin Release */
	}
	if (insflag)
	{
		stat_print (TS_COLS - 25, "INS", NULL, NULL);		/* INSert status */
	}
	else
	{
		stat_print (TS_COLS - 25, "OVR", NULL, NULL);		/* OVeRwrite status */
	}

	/* Macro indicator: REC / PLY / blanks */
	status_macro (1);

	if (helplines)		/* Don't show redundant msg */
	{
		return;
	}
	else
	{
		stat_print (TS_COLS - 11, "^J for help", NULL, NULL);
	}
}
/* #######################################################################
 * int prompt (int col, char *st1, ...)
 * purpose:
 *     Show a prompt on the prompt line (the same row the edit window
 *     overlaps): copy the edit-window background under it, print the
 *     formatted text in PROMPTATTR and tell curses to repaint the edit
 *     window on the next refresh so the prompt is only an overlay.
 * returns:
 *     The 0-based column just past the prompt text - where an input
 *     echo may begin (prompt_st tracks its echo cursor from this).
 * parameters:
 *     int col: 0-based column for the prompt.
 *     char *st1: printf-style format string.
 *     ...: printf arguments for st1.
 * notes:
 *     Variadic on purpose: several call sites pass int/long printf
 *     arguments. The formatting goes through vsprintf into a local
 *     buffer - keep the format bounded.
 * ####################################################################### */
int prompt (int col, char *st1, ...)
{
	va_list	args;
	char	pbuf[256];

	va_start (args, st1);
	vsprintf (pbuf, st1, args);
	va_end (args);

	ts_copy_bg ();			/* Editwin background under the prompt */
	ts_attr_set (TS_WIN_PROMPT, PROMPT_VIDEO);
	ts_set_cursor (TS_WIN_PROMPT, 0, col);
	ts_addstr (TS_WIN_PROMPT, pbuf);
	ts_clrtoeol (TS_WIN_PROMPT);
	ts_refresh (TS_WIN_PROMPT);
	ts_touch (TS_WIN_EDIT);		/* Tell curses to redraw on next flush */
	return (col + (int) strlen (pbuf));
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
	prompt (TS_COLS - strlen (strptr) - 3, "  %s", strptr, NULL, NULL);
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
	int		pcol;			/* The echo's ABSOLUTE cursor column */
	char	editing;

	ts_attr_set (TS_WIN_STATUS, TS_ATTR_BOLD);
	status (0, "BS or DEL erase, ^P enters control codes", NULL, NULL);
	stat_print (TS_COLS - 12, "^U to abort", NULL, NULL);
	ts_attr_set (TS_WIN_STATUS, TS_ATTR_NORMAL);

	pcol = prompt (0, st1, st2, NULL, NULL);	/* Prompt user; the echo
							 * starts just past it */
	ts_attr_set (TS_WIN_PROMPT, TS_ATTR_NORMAL);	/* Don't hilite user text */
	editing   = 1;
	scresult  = 0;
	abortflag = 0;

	while (editing)
	{
		keyin = wait_key ();
		switch (keyin)
		{
		case TS_KEY_ENTER:
		case '\r':
			editing = 0;
			break;

		case TS_KEY_DC:
		case TS_KEY_BACKSPACE:
		case BS:
		case DEL:
			if (scresult)
			{
				scresult--;
				pcol--;			/* The echo is append-only:
						 * the deleted char sat at the
						 * cursor */
				ts_set_cursor (TS_WIN_PROMPT, 0, pcol);
				ts_clrtoeol (TS_WIN_PROMPT);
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
				ts_beep ();		/* Buffer overflow error */
#ifdef AMIGA
				Delay (50);	/* dos.library: 50 ticks = 1s */
#else
				sleep (1);  	/* For slow terminals */
#endif
				break;
			}
			keyin = (wait_key () & 0x1F);		/* Xlate to ctl-code */
			/* FALLTHRU */
		default:
			if (keyin > 255)	/* Unhandled extended key (F-Keys etc.) */
			{
				ts_beep ();
				break;
			}
			if (scresult >= inlen)
			{
				ts_beep ();
#ifdef AMIGA
				Delay (50);	/* dos.library: 50 ticks = 1s */
#else
				sleep (1);
#endif
				break;
			}
			if (keyin == 0)	/* Not compatible with */
			{
				ts_beep ();			/* standard C functions */
				break;
			}
			if (iscntrl (keyin))
			{
				ts_put_cell (TS_WIN_PROMPT, keyin | '@', CONTROL_VIDEO);
			}
			else
			{
				ts_addch (TS_WIN_PROMPT, keyin);
			}
			pcol++;
			*(inputst + scresult++) = keyin;
			break;
		}
		/* Needed for earlier curses releases: */
		ts_refresh (TS_WIN_PROMPT);
	}
	*(inputst + scresult) = '\0';	/* Terminator */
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
		macro_error ();
	}
	keyin = wait_key ();
	if (keyin > 255)	/* Unhandled extended key (F-Keys etc.) */
	{
		ts_beep ();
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
	unsigned	attributes = 0;	/* TS_ATTR_* bits */
	char	hardflag;	/* Hard CR flag */

	i = column (line);	/* Present column no */
	ts_set_cursor (TS_WIN_EDIT, row - 1, i > scr_ybeg ? i - scr_ybeg : 0);
	ts_clrtoeol (TS_WIN_EDIT);

	/* Start highlight at start of each line */
	if ((line >= blk_beg) && (line <= blk_end))
	{
		attributes = BLOCK_VIDEO;
	}

	ii = 0;
	hardflag = FALSE;
	/* The walk runs until a real newline or the padding's NUL - a
	 * screen taller than the buffer's original do_alloc padding
	 * (the resize-growth class) paints blank rows past the text,
	 * and the NUL is where the padding ends. Without the check the
	 * walk reads past the buffer (the SIGBUS the resize stress
	 * caught). THE GAP-JUMP RUNS BEFORE THE TERMINATOR TEST: the
	 * walk enters the gap at the cursor (every paint of an edited
	 * line does) and the gap's STALE bytes - the line's old
	 * content - may hold a '\n'; testing before the jump ended the
	 * walk mid-line and the row kept its previous cells (the
	 * render split the H grid scenario caught: "abcxx...def" and
	 * "line01 of thirty" on two rows with the buffer correct at
	 * L 1 C 19). */
	for (;;)
	{
		if ((line > gap_beg) && (line < gap_end))
		{
			line = gap_end;
		}
		if (*line == '\n' || *line == '\0')
		{
			break;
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
			attributes = BLOCK_VIDEO;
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
					ts_put_cell (TS_WIN_EDIT, tmp, attributes);
				}
				else if (cntlflag)	/* User toggle */
				/* Display control chars, DEL as underlined CAPS */
				{
					ts_put_cell (TS_WIN_EDIT, tmp | '@', CONTROL_VIDEO);
					/*wattroff(editwin, A_UNDERLINE);*/
				}
				if (j >= scr_yend)
				{
					/*wattroff(editwin, A_BOLD);*/
					attributes = 0;
					line = (next_line (line)); /* Quit @ RM */
					/* next_line is bounded at txt_end
					 * (the 2026-12-08 fix that kept it
					 * out of the padding) - from the
					 * marker's bytes it PARKS at the
					 * marker's own start. Handing that
					 * to the next row re-paints the
					 * marker there, every row down the
					 * page (the vertical marker stack
					 * the narrow-window shrink caught:
					 * the line + marker reaching the
					 * right edge). The row after the
					 * marker's own row is the padding:
					 * blank. */
					if (line == txt_end)
					{
						line = txt_end + 5;
					}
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
	/* Newline reached - or the padding's NUL (the screen taller
	 * than the startup padding): park on the NUL. The next row's
	 * dsp_line exits at once (a blank row); advancing past the
	 * NUL would read past the buffer. */

	if (*line == '\0')
	{
		return (line);
	}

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
		/* Hard CR indicator */
		ts_set_cursor (TS_WIN_EDIT, row - 1, TS_COLS - 1);
		ts_put_cell (TS_WIN_EDIT, '<', FLAG_VIDEO);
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
	ts_update (TS_WIN_EDIT);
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
 *     TS_COLS).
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

	if (!display_stale && txt_y == last_y && scr_ybeg == last_beg &&
		tabdef == last_tab && TS_COLS == last_cols &&
		rt_marg == last_marg)
	{
		return;
	}
	last_y = txt_y;
	last_beg = scr_ybeg;
	last_tab = tabdef;
	last_cols = TS_COLS;
	last_marg = rt_marg;

	ts_attr_set (TS_WIN_RULER, TS_ATTR_REV);	/* The ruler draws in reverse video */
	ts_set_cursor (TS_WIN_RULER, 0, 0);
	ts_clrtoeol (TS_WIN_RULER);
	/* The ruler ends at the R mark: with a right margin set, nothing
	 * is drawn beyond it (WordStar style). */
	for (c = 0; c < TS_COLS && (rt_marg == 0 || scr_ybeg + c <= rt_marg); c++)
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
		ts_addch (TS_WIN_RULER, ch);
	}
	/* The V is the one character exempt from the extent: when the
	 * cursor is past the R mark (an overflowed word, margin
	 * release, loaded long lines), it is drawn alone on the blank
	 * stretch - the user keeps a guide. */
	if (rt_marg > 0 && txt_y > rt_marg &&
		txt_y >= scr_ybeg && txt_y - scr_ybeg < TS_COLS)
	{
		ts_set_cursor (TS_WIN_RULER, 0, txt_y - scr_ybeg);
		ts_addch (TS_WIN_RULER, 'V');
	}
	ts_attr_set (TS_WIN_RULER, TS_ATTR_NORMAL);
	ts_update (TS_WIN_RULER);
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
	if (resize_owed)			/* A resize landed during an */
	{					/* overlay read: apply it now */
		resize_owed = 0;
		resize_apply ();
		status_line ();
		disp_mode = dpage;
	}
	scr_xend = scr_xbeg + editlines - 1;
	scr_yend = scr_ybeg + TS_COLS  - 1;

	/* New screen limits */
	if ((disp_mode == dpages) &&	/* Force 1/2 screen scroll (for search) */
		(txt_x < (scr_xbeg) || txt_x > (scr_xend)))
	{
		scr_xbeg = txt_x <= (editlines)/2 ? 1 : txt_x - (editlines)/2;
		scr_xend = scr_xbeg + editlines - 1;
	}
	else if (txt_x < scr_xbeg)		/* Cursor past top of screen? */
	{
#ifdef AMIGA
		/* The mirror of the down-side gate (round sixteen): the
		 * one-line dscrldn conversion is for the PURE view move
		 * only - the buffer-changing dtoeos (a backspace join
		 * at the top row) must fall to dpage's full repaint,
		 * or the stale-pixel class returns (the marker's old
		 * pixels riding the shift down: the [EOF] convoy's
		 * up-side). */
		if (scr_xbeg == txt_x + 1 && disp_mode == dnothing)
#else
		if (scr_xbeg == txt_x + 1)	/* 1 line? */
#endif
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
#ifdef AMIGA
		/* The ONE-LINE scroll shortcut: ONLY for a pure view
		 * move (key_scan's default dnothing - the cursor keys).
		 * The buffer-changing modes (dinsln: the RETURN/^N
		 * insert at the bottom) MUST fall through to the full
		 * dpage repaint: a pixel shift assumes every row's
		 * pixels still render its line, which a buffer change
		 * violates (the stale [EOF]-marker class: the old
		 * marker pixels rode up one row as the "rendering" of
		 * a line that was no longer the marker row). */
		if (txt_x == scr_xend + 1 && disp_mode == dnothing)
		{
			disp_mode = dscrlup;
			scr_xbeg++;
			scr_xend = scr_xbeg + editlines - 1;
		}
		else
#endif
		{
			disp_mode = dpage;
			scr_xend = txt_x;
			scr_xbeg = scr_xend - editlines + 1;
		}
	}

	if (txt_y < scr_ybeg)			/* Cursor to left of screen? */
	{
		scr_ybeg = txt_y - (txt_y-1) % (TS_COLS/2);
		disp_mode = dpage;
	}
	else if (txt_y > scr_yend)		/* Cursor to right of screen? */
	{
		scr_ybeg = txt_y - TS_COLS/2 - (txt_y-1) % (TS_COLS/2);
		disp_mode = dpage;
	}
	scr_yend = scr_ybeg + TS_COLS - 1;

	ts_scroll_ok (TS_WIN_EDIT, TRUE);	/* Default: allow hardware scrolling */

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
		ts_set_cursor (TS_WIN_EDIT, txt_x - scr_xbeg, 0);
#if defined(DOS) || defined(AMIGA)
		ts_delete_line (TS_WIN_EDIT);	/* PDCurses: a reliable VGA shift -
					 * at the cursor's own row (the deleted
					 * line's row); the shift IS the update */
#ifdef AMIGA
		/* The TAIL REPAINT (round seventeen's lesson, the
		 * other direction): the Amiga's flat window has no
		 * curses buffer for the post-shift refresh - any
		 * stale pixels below the cursor would RIDE the shift
		 * up one row per join and never get cleaned by the
		 * single exposed-row paint (the [EOF]-shaped ghost
		 * below the marker). The tail corrects them all; the
		 * collected runs keep it to a few ms. */
		disp_page (txt_x, scr_xend);
#endif
#else
		/* The ncurses hardware delete desyncs the display at the
		 * marker boundary: repaint the rows below instead. */
		disp_page (txt_x, scr_xend);
#endif
		break;

	case dinsln:  			/* Insert new line or redisplay from ln. above */
		ts_set_cursor (TS_WIN_EDIT, txt_x - scr_xbeg, 0);
#if defined(DOS) || defined(AMIGA)
		ts_insert_line (TS_WIN_EDIT);	/* PDCurses: a reliable VGA shift -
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
#if !defined(DOS) && !defined(AMIGA)
		/* The hardware insert-line is disabled (it desyncs the
		 * display at the marker boundary), so the rows BELOW the
		 * new line no longer shift physically: repaint the tail.
		 * Appending at the buffer end leaves this loop empty. */
		disp_page (txt_x + 1, scr_xend);
		ts_update (TS_WIN_EDIT);
#endif
		break;

	case dpage:					/* Display new page */
	case dpages:				/* Same, but flags 1/2 screen scroll */
		ts_scroll_ok (TS_WIN_EDIT, FALSE);	/* Curses bug: hardware codes bad here */
		disp_page (scr_xbeg, scr_xend);
		break;

	case dscrlup:				/* Scroll up */
		ts_set_cursor (TS_WIN_EDIT, 0, 0);
#if defined(DOS) || defined(AMIGA)
		ts_delete_line (TS_WIN_EDIT);	/* PDCurses: a reliable VGA shift */
#ifdef AMIGA
		disp_page (scr_xend, scr_xend);	/* the exposed bottom row */
#endif
#else
		disp_page (scr_xbeg, scr_xend);	/* No hw shift: repaint all */
#endif
		break;

	case dscrldn:				/* Scroll down */
		ts_set_cursor (TS_WIN_EDIT, 0, 0);
#if defined(DOS) || defined(AMIGA)
		ts_insert_line (TS_WIN_EDIT);	/* PDCurses: a reliable VGA shift */
#ifdef AMIGA
		disp_page (scr_xbeg, scr_xbeg);	/* the exposed top row */
#endif
#else
		disp_page (scr_xbeg, scr_xend);	/* No hw shift: repaint all */
#endif
		break;

	case dnothing:
		break;
	}
	ts_scroll_ok (TS_WIN_EDIT, FALSE);	/* Disable hardware scrolling for help, etc.*/

	/* Hide the terminal cursor while the status, ruler and text
	 * cells are updated: the hardware cursor travels to every
	 * written cell and would be visible in the status line
	 * (the flicker). Shown again at the end, placed by the edit
	 * window's refresh. On terminals without cursor hiding
	 * (civis) curs_set() fails and is ignored - there the
	 * hardware limitation remains. */
	ts_cursor_visible (0);

	/* update cursor position in status line */
	status_linecol (0);

	/* keep the macro indicator in sync (REC / PLY) */
	status_macro (0);

	/* keep the tab ruler in sync (row 1) */
	ruler_paint ();
	display_stale = 0;			/* the invalidation is spent
						 * once the tracked parts
						 * are repainted */

	/* Restore cursor */
	ts_set_cursor (TS_WIN_EDIT, txt_x - scr_xbeg, txt_y - scr_ybeg);
	/* One physical update for all windows; the edit window is
	 * refreshed last, so the terminal cursor ends in the text -
	 * the status and ruler refreshes never move it (no flicker). */
	ts_update (TS_WIN_EDIT);
	ts_flush ();

	ts_cursor_visible (1);
}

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
void xw_printw (int w, char *string1, ...)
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
			On = !On;
		}
		else if (On)
		/* Note: bold needed for b/w systems: */
		{
			ts_put_cell (w, *xstring, FLAG_VIDEO | TS_ATTR_BOLD);
		}
		else
		{
			ts_addch (w, *xstring);
		}
	}
}

