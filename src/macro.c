/* #######################################################################
 * macro.c - TextStar: macro recording and replay.
 * purpose:
 *     The keystroke macros: the ONE input funnel ts_getkey() (during
 *     a replay the macro feed is served before the terminal is
 *     touched), the record/replay state machine, the type-ahead
 *     suppression (macro_drain - ESC/^U abort), the pass-boundary
 *     decision and the buffer-full auto-stop.
 * notes:
 *     All macro state is static to this file; the editors read it
 *     through macro_entry()/macro_replaying(). The funnel never
 *     paints - display() owns the screen.
 * ####################################################################### */

#include "ts.h"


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
 * int macro_state (void)
 * purpose:
 *     The macro activity state for the status line's indicator.
 * returns:
 *     1 = a recording runs (REC), 2 = a replay runs (PLY), 0 = idle.
 * parameters:
 *     None.
 * ####################################################################### */
int macro_state (void)
{
	if (recording)
	{
		return (1);
	}
	return (replaying ? 2 : 0);
}
/* #######################################################################
 * void macro_error (void)
 * purpose:
 *     Mark the replay-error flag: prompt_key calls this when a
 *     message carries the "error:"/"warning:" prefix, so a '*'
 *     replay stops after the pass. Y/N prompts carry no prefix and
 *     never trip it.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void macro_error (void)
{
	macro_errflag = TRUE;
}
