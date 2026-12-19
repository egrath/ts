/* #######################################################################
 * command.c - TextStar key dispatch.
 * purpose:
 *     Everything between the keyboard and the commands: key_scan() is
 *     the main input routine (one call = one keystroke handled), with
 *     the WordStar two-key menus ^Q (quick/curor commands), ^K (block
 *     and file commands) and ^O (onscreen toggles) plus the alarm()
 *     trampolines that time out the help screens on UNIX.
 * notes:
 *     key_scan() sets disp_mode = dnothing by default; every command
 *     case is responsible for requesting the repaint it needs. Typing
 *     falls through to add_text() in the default case. RETURN
 *     auto-indents: the new line starts at the same column as the
 *     current one - the leading whitespace run (spaces/tabs,
 *     byte-exact) is carried over, the after-cursor remainder trimmed;
 *     one all-or-nothing gap-space check guards the whole split.
 * ####################################################################### */

#include "ts.h"

/* #######################################################################
 * void key_scan (void)
 * purpose:
 *     The main user input routine, called in a loop from main(): read
 *     one keystroke and dispatch it - cursor movement, scrolling,
 *     reformatting, help, the two-key menus, toggles, deletions, undo,
 *     and (default case) plain text entry. Also routes the newline
 *     into the buffer and handles TS_KEY_RESIZE repaints.
 * returns:
 *     Nothing; the dispatched handler performs the action and leaves
 *     the wanted repaint in disp_mode.
 * parameters:
 *     None.
 * notes:
 *     At entry, a finished or aborted macro replay is taken here
 *     (macro_entry): key_scan returns without reading a key so the
 *     main loop's display() repaints - the PLY indicator clears and
 *     the cursor lands back in the text.
 *     While warnflag is set (a warning on screen) the first keystroke
 *     is consumed just to repaint the text - RETURN/SPACE clear the
 *     warning instead of acting. Alphabetics in the menus are masked
 *     to their control codes so upper/lowercase both work.
 * ####################################################################### */
void key_scan (void)
{
	int	old_x;
	int	ch;
	int warnflag2;
	int	peek = -1;			/* The ESC-sequence peek bytes */
	int	c2 = -1;
	int	c3 = -1;
	int	drain;				/* The resize-storm collapse */

	disp_mode = dnothing;		/* Default to no redisplay */

	if (macro_entry ())			/* A replay ended/aborted: no key */
	{
		return;					/* - display() repaints (PLY off) */
	}

	warnflag2 = warnflag;
	if (warnflag)				/* Avoid instant overwrite of warnings */
	{
		ch = ts_getkey (TS_WIN_PROMPT);
		ts_refresh (TS_WIN_EDIT);
		warnflag = 0;
	}
	else
	{
		ch = ts_getkey (TS_WIN_EDIT);	/* Await keystroke */
	}
	switch (ch)
	{

	/* --------- CURSOR MOVEMENT COMMANDS --------- */
	case CNTRL_E:					/* up */
	case TS_KEY_UP:
		txt_x = move_x (txt_x - 1);
		break;

	case CNTRL_X:					/* down */
	case TS_KEY_DOWN:
		txt_x = move_x (txt_x + 1);
		break;

	case CNTRL_S:					/* left char */
	case TS_KEY_LEFT:
		txt_y = move_y (moveback, movechar);
		break;

	case CNTRL_D:					/* right char */
	case TS_KEY_RIGHT:
		txt_y = move_y (movefwd, movechar);
		break;

	case CNTRL_A:					/* back word */
	case TS_KEY_SLEFT:
		txt_y = move_y (moveback, moveword);
		break;

	case CNTRL_F:					/* forward word */
	case TS_KEY_SRIGHT:
		txt_y = move_y (movefwd, moveword);
		break;

	case TS_KEY_HOME:					/* Home = start of line (^Q S) */
		txt_y = line_y (1);
		break;

	case TS_KEY_END:					/* End = end of line (^Q D) */
		txt_y = line_y (INT_MAX);	/* No cap: lines can be very long */
		break;

	/* --------- SCROLLING --------- */

	case CNTRL_Z: 			/* Forward line */
	case TS_KEY_SUSPEND:       /* Workaround: ncurses maps ^z to this */
	case TS_KEY_SF:
		old_x = txt_x;
		scr_xbeg++;
		disp_mode = dscrlup;
		if (txt_x < scr_xbeg)
		{
			txt_x = move_x (scr_xbeg);
			if (old_x == txt_x)
			{
				scr_xbeg--;
				disp_mode = dnothing;
			}
		}
		break;

	case CNTRL_W:			/* Back line */
	case TS_KEY_SR:
		if (scr_xbeg > 1)
		{
			scr_xbeg--;
			scr_xend--;
			if (txt_x > scr_xend)
			{
				txt_x = move_x (scr_xend);
			}
			disp_mode = dscrldn;
		}
		break;

	case CNTRL_C:			/* Forward page */
	case TS_KEY_NPAGE:
		old_x = txt_x;		/* old cursor line */
		txt_x = move_x (txt_x + editlines - 1); /* calc new cursor ln */
		scr_xbeg += txt_x - old_x;	/* add lines to screen */
		disp_mode = dpage;
		break;

	case CNTRL_R:			/* Back page */
	case TS_KEY_PPAGE:
		old_x = txt_x;
		txt_x = move_x (txt_x - (editlines - 1));
		old_x -= txt_x;
		scr_xbeg = (scr_xbeg <= old_x ? 1 : scr_xbeg - old_x);
		disp_mode = dpage;
		break;

	/* --------- TEXT REFORMAT --------- */

	case CNTRL_B:
		reform ();
		break;

	/* --------- HELP --------- */
	case CNTRL_J:
	case TS_KEY_HELP:
		if (helplines)	/* Help already present */
		{
			key_err ();
			break;
		}
		if (TS_COLS < 80 || TS_LINES < 24)
		{
			/* The help tables are a fixed 80x12 block: below
			 * 80x24 the render would garble. The transient
			 * warning dismisses on the next keystroke. */
			ts_beep ();
			warning ("error: window too small for help ");
			warnflag = 1;
			break;
		}
		do_help (PRIMARY, TS_WIN_EDIT);
		ts_attr_set (TS_WIN_EDIT, PROMPT_VIDEO);
		ts_set_cursor (TS_WIN_EDIT, HELP_PROMPT_ROW, 0);
		ts_addstr (TS_WIN_EDIT, "Press any key");
		ts_attr_set (TS_WIN_EDIT, TS_ATTR_NORMAL);
		ts_refresh (TS_WIN_EDIT);
		ch = wait_key ();
		if ((ch < 255) && (ch >= '@'))
		{
			ch &= 0x1F;	/* mask alphabetics */
		}
		switch (ch)
		{
		case CNTRL_Q:
			quick_hlp ();
			break;

		case CNTRL_K:
		case ESC:
			block_hlp ();
			break;

		case CNTRL_O:
			onscr_hlp ();
			break;
		}
		status_line ();			/* Repaint status line */
		disp_mode = dpage;		/* Repaint text */
		break;

	/* --------- REPEAT FIND or REPLACE --------- */

	case CNTRL_L:
	case 0x1C:			/* "^\" in case ^L is arrow key */
	case TS_KEY_SFIND:
		rep_find ();
		break;

	/* --------- EXTENSIONS --------- */

	case CNTRL_Q:				/* "Quick" commands */
		warning ("^Q-");
		q_key ();
		break;

	case ESC:				/* ^K-substitute, or a RAW escape
						 * sequence: a DEL key on a termi-
						 * nal whose terminfo lacks the
						 * delete-char capability (kdch1,
						 * e.g. vt100) sends ESC [ 3 ~
						 * untranslated */
		if (macro_replaying ())
		{
			/* The peek below reads the TERMINAL - during a
			 * replay the ESC's tail lives in the macro feed
			 * instead: a recorded ESC [ 3 ~ replays as the
			 * deletion, any other fed ESC opens the menu. */
			if (macro_esc_peek ())
			{
				break;
			}
			warning ("ESC-");
			k_key ();
			break;
		}
		/* Peek past the ESC, non-blocking: the terminal sends
		 * a sequence as one write, so the bytes are queued
		 * already. A lone ESC peeks -1 and opens the menu
		 * with no delay. */
		peek = ts_peek_key ();
		if (peek == '[')		/* A CSI sequence */
		{
			c2 = ts_peek_key ();
			if (c2 == '3')
			{
				c3 = ts_peek_key ();
				if (c3 == '~')	/* ESC [ 3 ~ = DEL key */
				{
					/* The peek bypasses the funnel -
					 * record the tail explicitly so a
					 * replay can feed it back. */
					macro_rec ('[');
					macro_rec ('3');
					macro_rec ('~');
					del_left ();
					break;
				}
			}
		}
		/* Not our sequence: give the bytes back (LIFO, skipping
		 * -1) and run the menu - the old behavior verbatim. */
		if (c3 != -1)
		{
			ts_unread_key (c3);
		}
		if (c2 != -1)
		{
			ts_unread_key (c2);
		}
		if (peek != -1)
		{
			ts_unread_key (peek);
		}
		warning ("ESC-");
		k_key ();
		break;

	case CNTRL_K:				/* Block/Saving commands */
		warning ("^K-");
		k_key ();
		break;

	case CNTRL_O:				/* Onscreen commands */
		warning ("^O-");
		o_key ();
		break;

	/* --------- MACROS --------- */

	case CNTRL_V:				/* Macro replay (once) */
		macro_start (1, FALSE);
		break;

	/* --------- TOGGLES --------- */

	case TS_KEY_IC:				/* INSert on/off */
	case TS_KEY_EIC:
		insflag = !insflag;
		if (insflag)
		{
			stat_print (TS_COLS - 25, "INS", NULL, NULL);
		}
		else
		{
			stat_print (TS_COLS - 25, "OVR", NULL, NULL);
		}
		break;

	case CASE_INVERT:		/* Change case of char. */
		case_invert ();
		break;

	/* --------- TEXT DELETION --------- */

	case TS_KEY_BACKSPACE:
	case TS_KEY_DC:
	case BS:				/* Destructive BS */
	case DEL:				/* delete key */
		del_left ();
		break;

	case CNTRL_G:			/* Delete character under cursor */
		/* Refuse BEFORE saving for undo - a refused ^G (only at
		 * the [EOF] marker) must not leave a phantom undo
		 * entry: the next ^U would insert the never-deleted
		 * character at the cursor. Deleting the newline before
		 * the marker is allowed (it joins the last line with
		 * the marker line). */
		if (gap_end >= txt_end)
		{
			break;	/* Silent no-op, as del_right() always did */
		}
		if (!undel_save (gap_end, 1, FORWARD))
		{
			break;
		}
		del_right ();
		break;

	case CNTRL_T:			/* Delete word right */
		del_word ();
		break;

	case CNTRL_Y:			/* Delete cursor line */
	case TS_KEY_DL:
		del_line ();
		break;

	/* ------- UNDO COMMAND -------- */
	case CNTRL_U:
		undel ();
		break;

	/* --------- TEXT ENTRY --------- */

	case TS_KEY_ENTER:
	case '\r':			/* RETURN key */
		if (warnflag2)	/* CR removes warnings */
		{
			break;
		}
		if (split_line (0))
		{
			disp_mode = dinsln;
		}
		break;

	case ' ':
		if (warnflag2)	/* Space removes warnings */
		{
			break;
		}
		/* FALLTHRU */
	default:
		if (ch == TS_KEY_RESIZE)	/* Terminal was resized */
		{
			/* Collapse the drag-storm: pop the queued
			 * resize keys. Peek CONSUMES, so a real key
			 * met on the way is pushed back untouched -
			 * the first drain ate the queue's head and a
			 * typed character vanished mid-storm. */
			drain = ts_peek_key ();
			while (drain == TS_KEY_RESIZE)
			{
				drain = ts_peek_key ();
			}
			if (drain != -1)
			{
				ts_unread_key (drain);	/* Restore it */
			}
			resize_apply ();	/* Re-read the size, rebuild
						 * the windows, invalidate
						 * the tracked painters */
			repaint ();		/* Status line, erase, dpage -
						 * display()'s head re-centers
						 * a cursor that fell outside */
			break;
		}
		if (ch > 255)	/* Unhandled extended key code */
		{
			key_err ();
		}
		else
		{
			add_text (ch);				/* All else is text */
		}
		break;
	}
	warnflag2 = 0;
	return;
}

/* --------------------------------------
 * alarm() handlers for the timed help screens.
 * signal() requires a void (*)(int) function; the help
 * routines themselves take no arguments.
 * (Only used on UNIX - DOS shows the help screens at once.)
 */
#ifdef UNIX
/* #######################################################################
 * static void alarm_quick_hlp (int sig)
 * purpose:
 *     alarm() trampoline: refresh the ^Q help screen when the 2-second
 *     menu timeout expires.
 * returns:
 *     Nothing.
 * parameters:
 *     int sig: the signal number (unused, SIGALRM).
 * notes:
 *     signal() requires a void (*)(int) handler while quick_hlp()
 *     takes no arguments - UNIX only, DOS shows the help at once.
 * ####################################################################### */
static void alarm_quick_hlp (int sig)
{
	(void) sig;		/* Unused */
	quick_hlp ();
}
/* #######################################################################
 * static void alarm_block_hlp (int sig)
 * purpose:
 *     alarm() trampoline: refresh the ^K help screen on menu timeout.
 * returns:
 *     Nothing.
 * parameters:
 *     int sig: the signal number (unused, SIGALRM).
 * notes:
 *     UNIX only; see alarm_quick_hlp().
 * ####################################################################### */
static void alarm_block_hlp (int sig)
{
	(void) sig;		/* Unused */
	block_hlp ();
}
/* #######################################################################
 * static void alarm_onscr_hlp (int sig)
 * purpose:
 *     alarm() trampoline: refresh the ^O help screen on menu timeout.
 * returns:
 *     Nothing.
 * parameters:
 *     int sig: the signal number (unused, SIGALRM).
 * notes:
 *     UNIX only; see alarm_quick_hlp().
 * ####################################################################### */
static void alarm_onscr_hlp (int sig)
{
	(void) sig;		/* Unused */
	onscr_hlp ();
}
#endif

/* #######################################################################
 * void q_key (void)
 * purpose:
 *     The ^Q "quick" command menu: wait for the second key and
 *     dispatch - file top/bottom, find/replace, line start/end, goto
 *     line, delete to end of line, the paste-mode and insert-mode
 *     toggles, the macro record toggle (^Q M) and the macro replay
 *     prompt (^Q E). Two-key command: main() prints the
 *     "^Q-" prompt before calling this.
 * returns:
 *     Nothing; the executed command updates the cursor/screen state.
 * parameters:
 *     None.
 * notes:
 *     When help windows are up, alarm(2) times the menu out (UNIX)
 *     or the help is shown at once (DOS). Alphabetics are masked to
 *     control codes so case does not matter; unknown keys beep via
 *     key_err().
 * ####################################################################### */
void q_key (void)
{
	int	keyin;
	int	old_x;
	char	*temp_ptr;

#ifdef UNIX
	if (helplines)
	{
		signal (SIGALRM, alarm_quick_hlp);
		alarm (2);
	}
#endif
	keyin = wait_key ();
	if (helplines)
	{
#ifdef UNIX
		if (alarm (0) == 0)		/* Clock expired */
		{
			ts_refresh (TS_WIN_HELP);
			ts_refresh (TS_WIN_PROMPT);
			keyin = wait_key ();	/* ..so get input again */
		}
#else
		do_help (QUICK, TS_WIN_HELP);	/* No alarm() on DOS: show at once */
		ts_refresh (TS_WIN_HELP);
#endif
	}
	if ((keyin < 255) && (keyin >= '@'))
	{
		keyin &= 0x1F;		/* Mask alphabetics */
	}

	switch (keyin)
	{
	case CNTRL_R:			/* To beginning of file: line 1, column 1 */
	case TS_KEY_PPAGE:
		txt_x = move_x (0);
		txt_y = line_y (1);
		break;

	case CNTRL_C:			/* To end of file: last line, last column */
	case TS_KEY_NPAGE:
		do
		{
			old_x = txt_x;
		}
		while ((txt_x = move_x (txt_x + 999)) != old_x);
		txt_y = line_y (INT_MAX);
		break;

	case CNTRL_F:			/* Find string */
		find_func ();
		break;

	case CNTRL_A:			/* Replace string */
		repl_func ();
		break;

	case CNTRL_S:			/* To start of line */
	case TS_KEY_LEFT:
		txt_y = line_y (1);
		break;

	case CNTRL_D:			/* To end of line */
	case TS_KEY_RIGHT:
		txt_y = line_y (INT_MAX);	/* No cap: lines can be very long */
		break;

	case CNTRL_I:			/* Seek line # */
		goto_line ();
		break;

	case CNTRL_V:			/* INSert on/off (moved from ^V) */
		insflag = !insflag;
		if (insflag)
		{
			stat_print (TS_COLS - 25, "INS", NULL, NULL);
		}
		else
		{
			stat_print (TS_COLS - 25, "OVR", NULL, NULL);
		}
		break;

	case CNTRL_P:			/* Paste mode on/off (auto-indent) */
		paste_mode = !paste_mode;
		break;

	case CNTRL_M:			/* Macro record toggle (M masks
					 * to ^M - a bare RETURN lands
					 * here too) */
		macro_record ();
		break;

	case CNTRL_E:			/* Macro replay: N passes or '*' */
		macro_replay ();
		break;

	case CNTRL_Y:			/* Delete to end of line */
	case TS_KEY_DC:
		temp_ptr = gap_end;
		while (gap_end < txt_end && *gap_end != '\n')
		{
			gap_end++;	/* leave \n there */
		}
		if (!undel_save (temp_ptr, gap_end - temp_ptr, FORWARD))
		{
			gap_end = temp_ptr;
			break;
		}
		disp_mode = dtoeol;
		mod = TRUE;
		break;

	case '0':				/* Jump to place marker n:  */
	case '1':				/* land immediately before  */
	case '2':				/* its anchored byte - the  */
	case '3':				/* exact drop position. An  */
	case '4':				/* unset or dead marker     */
	case '5':				/* (its byte was deleted)   */
	case '6':				/* just beeps */
	case '7':
	case '8':
	case '9':
		keyin -= '0';
		if (pmark[keyin] == NULL
			|| (pmark[keyin] > gap_beg
				&& pmark[keyin] < gap_end))
		{
			ts_beep ();
			break;
		}
		txt_ptr = pmark[keyin];
		txt_x += text_move ();
		txt_y = column (gap_end);
		disp_mode = dpage;
		break;

	case ' ':
		break;

	default:
		key_err ();
	}
}
/* #######################################################################
 * void k_key (void)
 * purpose:
 *     The ^K block and file command menu: block begin/end/hide/move/
 *     copy/delete, place-marker drop (^K 0-9), load file, save,
 *     save-as (name change), quit, exit,
 *     read/write block, file mode, info screen and the shell escape.
 * Two-key command: main() prints the "^K-" prompt before calling
 *     this.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Same timeout/masking scheme as q_key(). ^K W refuses to run when
 *     no block is marked (blk_err(1) beeps).
 * ####################################################################### */
void k_key (void)
{
	int	keyin;

#ifdef UNIX
	if (helplines)
	{
		signal (SIGALRM, alarm_block_hlp);
		alarm (2);
	}
#endif
	keyin = wait_key ();
	if (helplines)
	{
#ifdef UNIX
		if (alarm (0) == 0)		/* Clock expired */
		{
			ts_refresh (TS_WIN_HELP);
			ts_refresh (TS_WIN_PROMPT);
			keyin = wait_key ();	/* ..so get input again */
		}
#else
		do_help (BLOCK, TS_WIN_HELP);	/* No alarm() on DOS: show at once */
		ts_refresh (TS_WIN_HELP);
#endif
	}
	if ((keyin < 255) && (keyin >= '@'))
	{
		keyin &= 0x1F;	/* Mask alphabetics */
	}
	switch (keyin)
	{
	case CNTRL_B:		/* Begin block */
		block_funcs (1);
		break;
	case CNTRL_K:		/* End block */
		block_funcs (2);
		break;
	case CNTRL_H:		/* Clear block markers */
		block_funcs (3);
		break;
	case CNTRL_V:	/* Move */
		block_funcs (4);
		break;
	case CNTRL_C:	/* Copy */
		block_funcs (5);
		break;
	case CNTRL_Y:	/* Delete block */
		block_funcs (6);
		break;

	case CNTRL_L:			/* Load new file */
		new_file ();
		break;

	case CNTRL_Q:			/* Quit */
		quit_func ();
		break;

	case CNTRL_R:			/* read in */
		readblk ();
		break;

	case CNTRL_S:			/* Save */
		save_func ();
		break;

	case CNTRL_D:			/* Done */
		if (save_fname ())
		{
			mod = FALSE;
			new_file ();
		}
		break;

	case CNTRL_N:			/* Specify or change fileName */
		name ();
		break;

	case CNTRL_W:			/* Write block */
		if (blk_err (1))
		{
			break;
		}
		else
		{
			writeblk ();
		}
		break;

	case CNTRL_X:			/* eXit */
		exit_func ();
		break;

	case CNTRL_I:			/* Status */
		if (TS_COLS < 80 || TS_LINES < 24)
		{
			/* Same gate as the help: the info screen's fields
			 * assume the standard 80-column layout. */
			ts_beep ();
			warning ("error: window too small for information ");
			warnflag = 1;
			break;
		}
		info_func ();
		break;

	case CNTRL_F:			/* Change file mode */
		set_file_mode ();
		break;

	case '!':				/* Shell escape */
		do_shell ();
		break;

	case '0':				/* Drop place marker n on   */
	case '1':				/* the byte right of the    */
	case '2':				/* cursor: silent - riding  */
	case '3':				/* edits and the ^Q jump    */
	case '4':				/* are its own feedback; it */
	case '5':				/* dies with its byte       */
	case '6':
	case '7':
	case '8':
	case '9':
		pmark[keyin - '0'] = gap_end;
		break;

	case ' ':
		break;

	default:
		key_err ();
	}
}
/* #######################################################################
 * void o_key (void)
 * purpose:
 *     The ^O "onscreen" command menu: toggle control-character display
 *     (^O D), margin release (^O X), right margin (^O R), tab width
 *     (^O T) and full repaint (^O L).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Same timeout/masking scheme as q_key().
 * ####################################################################### */
void o_key (void)
{
	int	keyin;

#ifdef UNIX
	if (helplines)
	{
		signal (SIGALRM, alarm_onscr_hlp);
		alarm (2);
	}
#endif
	keyin = wait_key ();
	if (helplines)
	{
#ifdef UNIX
		if (alarm (0) == 0)		/* Clock expired */
		{
			ts_refresh (TS_WIN_HELP);
			ts_refresh (TS_WIN_PROMPT);
			keyin = wait_key ();	/* ..so get input again */
		}
#else
		do_help (ONSCREEN, TS_WIN_HELP);	/* No alarm() on DOS: show at once */
		ts_refresh (TS_WIN_HELP);
#endif
	}
	if ((keyin < 255) && (keyin >= '@'))
	{
		keyin &= 0x1F;				/* Mask alphabetics */
	}
	switch (keyin)
	{
	case CNTRL_D:					/* Toggle cntl. code display */
		cntlflag = !cntlflag;
		txt_y = column (gap_end);
		disp_mode = dpage;			/* Repaint screen */
		break;

	case CNTRL_X:					/* MR toggle */
		mar_rel ();
		break;

	case CNTRL_R:					/* Set right margin */
		rm_set ();
		break;

	case CNTRL_T:					/* set Tabs */
		tab_set ();
		break;

	case CNTRL_L:					/* Repaint */
		repaint ();
		break;

	case ' ':
		break;
	default:
		key_err ();
	}
}
