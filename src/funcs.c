/* #######################################################################
 * funcs.c - TextStar editor commands.
 * purpose:
 *     Everything a keystroke can DO: the find/replace machinery
 *     (find_func/repl_func/find/replace/rep_find), reformatting
 *     (reform), file I/O with line-ending translation (save/load,
 *     writeblk/readblk, save_fname/name), block operations
 *     (block_funcs), deletions and their undo saves (del_right/
 *     del_left/del_line/del_word/del_line/text_ins), text entry with
 *     word wrap (add_text), the crash-save signal handler (ts_abort),
 *     the info screen and the small help helpers.
 * notes:
 *     Commands are invoked from command.c's dispatch. They leave the
 *     wanted repaint in disp_mode (see display.c) and set mod = TRUE
 *     when the buffer changed. All file I/O is binary; line endings
 *     are translated according to filemode.
 * ####################################################################### */

#include "ts.h"
#include "version.h"

/* #######################################################################
 * void goto_line (void)
 * purpose:
 *     The ^Q I "go to line" command: prompt for a line number
 *     (pre-filled suggestion = current line) and jump there.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     A non-numeric answer beeps with "error: numeral expected"; the cursor lands
 *     on column 1 of the closest reachable line and the screen centers
 *     on it (dpages).
 * ####################################################################### */
void goto_line (void)
{
	int line_no;
	char pbuf[40];

	sprintf (pbuf, "Go to line [%d]: ", txt_x);
	if (prompt_st (pbuf, "", respptr, 5) > 0)
	{
		if (sscanf (respptr, "%d", &line_no) == 1)
		{
			/* Move to line number given; cursor to column 1 */
			txt_x = move_x (line_no);
			txt_y = line_y (1);
			disp_mode = dpages;
		}
		else
		{
			val_err ();	/* error: numeral expected */
		}
	}
}
/* #######################################################################
 * void tab_set (void)
 * purpose:
 *     The ^O T "set tab width" command: prompt for a value and accept
 *     only 2..32 (clamped by the parser at 1..32 for char arithmetic
 *     safety). Repaints the page since every TAB expands differently.
 * returns:
 *     Nothing.
 * parameters:
 *     None; writes tabdef.
 * notes:
 *     Recomputes txt_y - the cursor's column may shift with the new
 *     tab stops.
 * ####################################################################### */
void tab_set (void)
{
	int c;
	char pbuf[40];

	sprintf (pbuf, "Tab width [%d]: ", tabdef);
	if (prompt_st (pbuf, "", respptr, 2) > 0)
	{
		if ((sscanf (respptr, "%d", &c) == 1) && (c > 1) && (c <= 32))
		{
			tabdef = c;
			txt_y = column (gap_end);
			disp_mode = dpage;
		}
		else
		{
			val_err ();
		}
	}
}
/* #######################################################################
 * void rm_set (void)
 * purpose:
 *     The ^O R "set right margin" command: prompt for a value; 0
 *     switches the margin off (no wrapping), any other value sets the
 *     column the margin applies to. The margin drives ^B reformatting
 *     and the word wrap in add_text().
 * returns:
 *     Nothing.
 * parameters:
 *     None; writes rt_marg.
 * notes:
 *     No repaint needed - the margin only affects future typing. The
 *     status line shows the setting as "RM -" when off.
 * ####################################################################### */
void rm_set (void)
{
	int c;
	char pbuf[40];

	sprintf (pbuf, "Right margin [%d]: ", rt_marg);
	if (prompt_st (pbuf, "", respptr, 3) > 0)
	{
		if ((sscanf (respptr, "%d", &c) == 1) && (c >= 0))	/* 0 = no margin */
		{
			rt_marg = c;
		}
		else
		{
			val_err ();
		}
	}
}
/* #######################################################################
 * void reform (void)
 * purpose:
 *     The ^B reformat command: re-flow the paragraph from the cursor's
 *     line to the next hard CR (a line whose last character before the
 *     break is not a space) or the end of the text. Lines are joined
 *     (their leading whitespace eaten) and re-broken at the right
 *     margin, breaking before the word that would cross it. The final
 *     newline of the text is never joined away - the [EOF] marker
 *     stays on its own line. With no right margin (rt_marg = 0) there
 *     is nothing to reformat towards and the command returns at once.
 * returns:
 *     Nothing; the cursor ends after the last reformed line.
 * parameters:
 *     None.
 * notes:
 *     Beeps "error: need right-margin" when no margin is set (the error
 *     waits for any key, like key_err()). Does nothing (silently)
 *     while margin release (MRflag) is on - the MR status indicator
 *     explains the state. The line break
 *     needs one free byte in the gap (gap_beg + 1 < gap_end); a
 *     line with no space before the margin cannot be broken and beeps
 *     "warning: can't format text".
 * ####################################################################### */
void reform (void)
{
	char	*tmp_ptr;
	char	*ind_beg;		/* The paragraph's first line's first byte */
	char	*ind_end;		/* First byte past the paragraph's indent */
	long	col_cnt;
	int		ilen;			/* The indent's length */
	int		k;

	if (rt_marg == 0)
	{
		beep ();
		prompt_key ("error: need right-margin ");
		return;
	}
	if (MRflag)				/* Margin released: the user's own
				 * doing, the MR indicator explains it */
	{
		return;
	}
	disp_mode = dpage;		/* Always redraw screen */
	mod = TRUE;
	txt_ptr = start_line (gap_end);
	/* The paragraph's leading whitespace run (the cursor's line's
	 * own): carried to every re-broken line - the same block-indent
	 * semantics as the word wrap. The join strips the CONTINUATION
	 * lines' indents; this run is re-applied at each break. */
	ind_beg = txt_ptr;
	ind_end = ind_beg;
	while (ind_end < txt_end && *ind_end != '\n' &&
		(*ind_end == ' ' || *ind_end == '\t'))
	{
		ind_end++;
		if (ind_end == gap_beg)
		{
			ind_end = gap_end;	/* Jump the gap */
		}
	}
	ilen = ind_end - ind_beg;
	/* Process lines until hard CR or EOF reached */
	while (txt_ptr < txt_end)
	{
		col_cnt = 1;
		txt_ptr = start_line (gap_end);
		text_move ();
		txt_ptr = gap_end;
		while ((txt_ptr < txt_end) && (col_cnt <= rt_marg))
		/* Process characters until right margin reached */
		{
			switch (*txt_ptr)
			{
			case '\n':						/* Join lines */
				text_move ();
				/* Never join away the final newline of the
				 * text: it is the trailing newline the
				 * user typed with RETURN, and the reflow
				 * must not silently eat it. (^G MAY
				 * delete it - that is an explicit
				 * action.) */
				if (gap_end + 1 == txt_end)
				{
					txt_y = column (gap_end);
					return;
				}
				/* If hard CR, move cursor & quit */
				if ((*gap_beg != ' ') || (*(gap_end + 1) == '\n'))
				{
					txt_ptr++;
					text_move ();
					txt_x++;
					txt_y = column (gap_end);
					return;
				}
				/* Else eat whitespace, remove newline, & continue */
				do
				{
					txt_ptr = gap_end;
					if (blk_beg == gap_end)		/* Preserve blocks */
					{
						blk_beg++;
					}
					if (blk_end == gap_end)
					{
						blk_end++;
					}
					gap_end++;					/* Remove newline */
				}
				while (((*gap_end == ' ') || (*gap_end == '\t')) &&
						(gap_end < txt_end));
				break;

			case '\t':						/* Count hard TAB */
				col_cnt = col_cnt - (col_cnt - 1) % tabdef + tabdef;
				break;

			default:
				if (isprint (*txt_ptr))		/* ^chars. don't count */
				{
					col_cnt++;
				}
			}
			txt_ptr++;
		}
		/* Right margin reached; break line */
		text_move ();					/* Move gap */
		if (txt_ptr == txt_end)			/* Stop if EOF */
		{
			txt_y = column (gap_end);
			return;
		}
		txt_ptr = gap_beg;
		while ((*txt_ptr != ' ') &&	/* Find prev. SPACE */
				(*txt_ptr != '\n') &&	/* or error 		*/
				(col_cnt > ilen + 1))	/* Never inside the indent */
		{
			txt_ptr--;
			col_cnt--;
		}
		if (*txt_ptr != ' ')			/* Error */
		{
			txt_y = column (gap_end);
			beep ();
			prompt_key ("warning: can't format text ");
			return;
		}
		/* Break line if necessary */
		else if ((col_cnt == rt_marg + 1) && /* A "perfect fit!" */
				(*gap_end == '\n'))
		{
			if (blk_beg == gap_end)		/* Preserve blocks */
			{
				blk_beg++;
			}
			if (blk_end == gap_end)
			{
				blk_end++;
			}
			*++gap_beg = *gap_end++;	/* Goto next line */
			txt_ptr = gap_end;
		}
		else							/* Break line */
		{
			if (gap_beg + ilen + 1 >= gap_end)
			{
				tpa_err ();
				txt_y = column (gap_end);
				return;
			}
			tmp_ptr = gap_beg;
			gap_beg += ilen + 1;		/* Room for newline + indent */
			while (tmp_ptr >= txt_ptr)  /* First shift text */
			{
				*(tmp_ptr + ilen + 1) = *tmp_ptr;
				tmp_ptr--;
			}
			*(txt_ptr + 1) = '\n';		/* Break line */
			for (k = 0; k < ilen; k++)	/* The indent carry */
			{
				*(txt_ptr + 2 + k) = *(ind_beg + k);
			}
			txt_ptr += 2;
		}
		text_move ();					/* Move gap */
		txt_x++;
		txt_y = column (gap_end);
	}
}
/* #######################################################################
 * void mar_rel (void)
 * purpose:
 *     The ^O X "margin release" toggle: when on, the right margin does
 *     not word-wrap typed text and ^B refuses to reformat. Updates the
 *     MR status-line indicator.
 * returns:
 *     Nothing.
 * parameters:
 *     None; toggles MRflag.
 * ####################################################################### */
void mar_rel (void)
{
	MRflag = !MRflag;
	if (MRflag)
	{
		stat_print (COLS - 20, "MR", NULL, NULL);
	}
	else
	{
		stat_print (COLS - 20, "  ", NULL, NULL);
	}
}
/* #######################################################################
 * void case_invert (void)
 * purpose:
 *     The ^^ "invert case" command: invert the letter under the cursor
 *     in place (writing it back through out_char so block highlight
 *     stays correct) and advance the cursor one position.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Only the isprint() case is touched; the in-place write means
 *     txt_ptr must be re-synced to gap_end first (the cursor side of
 *     the gap).
 * ####################################################################### */
void case_invert (void)
{
	txt_ptr = gap_end;
	if (isprint (*txt_ptr))
	{
		out_char (*txt_ptr = invert (*txt_ptr));
		mod = 1;
	}
	txt_y = move_y (movefwd, movechar);	/* Advance cursor */
}
/* #######################################################################
 * void del_word (void)
 * purpose:
 *     The ^T "delete word" command: delete the word to the right of
 *     the cursor (stopping after a sentence punctuation . , :) plus
 *     the whitespace following it, then save the deleted range to
 *     the undo stack. The newline is a stop boundary and is never
 *     deleted as part of the word - a word at the end of the line
 *     leaves the line empty instead of joining the next line
 *     (WordStar). When nothing was deleted and the newline is next
 *     (an empty line, or the cursor at the line end), the newline
 *     itself is deleted.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Block markers are snapshotted and restored when the undo save
 *     fails (the user declined to delete without undo) - the gap is
 *     rewound to the start position.
 * ####################################################################### */
void del_word (void)
{
	char	*tmp_ptr, *tmp_blkbeg, *tmp_blkend;

	tmp_ptr = gap_end;
	tmp_blkbeg = blk_beg;
	tmp_blkend = blk_end;
	/* Delete the word - but the newline is a stop boundary and is
	 * never deleted: a word at the end of the line leaves the line
	 * empty instead of joining the next line (WordStar). */
	while (*gap_end != '\n' && del_right () &&
		(*(gap_end - 1) != '.') &&
		(*(gap_end - 1) != ',') &&
		(*(gap_end - 1) != ':') &&
		((*(gap_end - 1) != ' ' && *(gap_end - 1) != '\t') ||
		 (*gap_end == ' ' || *gap_end == '\t')))
		;
	/* The nuance: when nothing was deleted and the newline is next
	 * (an empty line, or the cursor at the line end), the newline
	 * itself is deleted - verified on real WordStar. */
	if (gap_end == tmp_ptr && *gap_end == '\n')
	{
		del_right ();
	}
	if (!undel_save (tmp_ptr, gap_end - tmp_ptr, FORWARD))
	{
		blk_beg = tmp_blkbeg;
		blk_end = tmp_blkend;
		gap_end = tmp_ptr;
	}
}
/* #######################################################################
 * void del_line (void)
 * purpose:
 *     The ^Y "delete line" command: move to the start of the line
 *     (line_y(1)), extend the gap over the whole line up to and
 *     including its newline - the scan is bounded by txt_end, so
 *     the [EOF] marker (which trails the last line inline when the
 *     text has no trailing newline) is never part of the deletion,
 *     saving the line to the undo stack first.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     On undo-save failure the line AND the cursor column are restored
 *     (del_line is careful not to lose text it cannot undo). Leaves
 *     the cursor at the same column on the line that moved up
 *     (disp_mode = dtoeos).
 * ####################################################################### */
void del_line (void)
{
	char	*tmp_ptr;
	int	old_y;

	old_y = txt_y;		/* Remember cursor column */
	line_y (1);			/* Shift gap backward (left) to BOL */
	if (gap_end < txt_end)
	{
		tmp_ptr = gap_end;
		/* The line's bytes only - the hunt is bounded by txt_end:
		 * with the [EOF] marker trailing the last line INLINE
		 * there is no newline before the marker, and the old
		 * unbounded hunt ran through it - the clamp then made
		 * the marker part of the deletion. */
		while (gap_end < txt_end && *gap_end != '\n')
		{
			gap_end++;
		}
		if (*gap_end == '\n')
		{
			gap_end++;		/* Eat the newline */
		}
		if (!undel_save (tmp_ptr, gap_end - tmp_ptr, FORWARD))
		{
			gap_end = tmp_ptr;	/* Restore the line ... */
			txt_y = 1;			/* ... and the cursor position */
			txt_y = line_y (old_y);
			return;
		}
		txt_y = 1;			/* txt_x unchanged */
		disp_mode = dtoeos;
		mod = TRUE;
	}
}
/* #######################################################################
 * int split_line (int keep_cursor)
 * purpose:
 *     Split the line at the cursor with auto-indent: the new line
 *     starts at the same column as the current one - the leading
 *     whitespace run (spaces/tabs, byte-exact) is carried over; when
 *     the cursor sits inside the run, the after-cursor remainder is
 *     trimmed so the new line starts at exactly the old line's
 *     column. Used by RETURN (key_scan) and ^N (insert_newline).
 *     Paste mode (^Q-P) turns the auto-indent off: the split is
 *     plain and any after-cursor whitespace stays on the new line -
 *     pasted text keeps its own indentation.
 * returns:
 *     1 when the split was done; 0 when the gap had no room for
 *     newline + indent (tpa_err()'d, nothing changed).
 * parameters:
 *     int keep_cursor: 0 = the cursor moves to the end of the new
 *     line's indent (RETURN); 1 = the cursor stays at the split point
 *     (the end of the line above, ^N).
 * notes:
 *     Sets mod = TRUE on success but does NOT set disp_mode - the
 *     callers choose (dinsln for RETURN, dpage for ^N, whose cursor
 *     position the dinsln fast path does not expect).
 * ####################################################################### */
int split_line (int keep_cursor)
{
	char	*line_beg;	/* The line's first character */
	char	*gap_old;	/* gap_beg at scan time */
	char	*p, *q;
	int	indent;
	int	i;
	int	old_y;

	line_beg = start_line (gap_end);
	gap_old = gap_beg;
	p = line_beg;
	indent = 0;
	while (p < txt_end && *p != '\n' && (*p == ' ' || *p == '\t'))
	{
		indent++;
		if (p == gap_old)
		{		/* The cursor char is next */
			p = gap_end;
		}
		else
		{
			p++;
		}
	}

	/* Paste mode: no auto-indent - the pasted text's own leading
	 * whitespace must land unchanged (RETURN and ^N both split
	 * here): the indent copies nothing and the after-cursor run
	 * stays on the new line, untrimmed. */
	if (paste_mode)
	{
		indent = 0;
	}

	/* Newline plus indent in one all-or-nothing space check - no
	 * half-inserted split. */
	if (gap_beg + indent + 1 >= gap_end)
	{
		tpa_err ();
		return (0);
	}

	old_y = txt_y;
	*++gap_beg = '\n';

	/* Copy the indent bytes after the newline: same walk, same gap
	 * jump; the destination stays below gap_end (the space is
	 * reserved above). */
	q = line_beg;
	i = indent;
	while (i-- > 0)
	{
		*++gap_beg = *q;
		if (q == gap_old)
		{
			q = gap_end;
		}
		else
		{
			q++;
		}
	}

	/* Trim the whitespace the after-cursor text still carries (the
	 * rest of the run, already in the indent): the new line starts
	 * at exactly the old line's column. Bounded by the scan end -
	 * trailing blanks on ordinary lines are never touched. Paste
	 * mode skips the trim: the remainder keeps its whitespace. */
	if (!paste_mode)
	{
		while (gap_end < p && (*gap_end == ' ' || *gap_end == '\t'))
		{
			gap_end++;
		}
	}

	txt_x++;
	txt_y = column (gap_end);
	mod = TRUE;

	if (keep_cursor)
	{
		/* ^N: the cursor returns to the split point - the end of
		 * the line above (on the inserted newline): the gap
		 * moves back over the indent + the newline (a pure gap
		 * move, the logical text unchanged). */
		i = indent + 1;
		while (i-- > 0)
		{
			*--gap_end = *gap_beg--;
		}
		txt_x--;
		txt_y = old_y;
	}
	return (1);
}
/* #######################################################################
 * void insert_newline (void)
 * purpose:
 *     Insert a line break at the cursor (^N): the text after the
 *     cursor moves to a new line, which is auto-indented like with
 *     RETURN (split_line). The cursor stays at the split point - the
 *     end of the line above. Named insert_newline (not insert_line)
 *     because <term.h> defines an insert_line curses capability
 *     macro.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Needs room for the newline plus the indent in the gap;
 *     tpa_err() when the gap is exhausted.
 * ####################################################################### */
void insert_newline (void)
{
	if (split_line (1))
	{
		disp_mode = dpage;
	}
}
/* #######################################################################
 * void repaint (void)
 * purpose:
 *     Full screen refresh (^O L, and the KEY_RESIZE handler): clear
 *     the edit window, mark the help state stale, request a full page
 *     repaint and rebuild the status line.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void repaint (void)
{
	status_line ();
	wclear (editwin);
	helpstate = REFRESH;
	disp_mode = dpage;
}
/* #######################################################################
 * void add_text (int ch)
 * purpose:
 *     The default key handler: insert printable text at the cursor
 *     (or overwrite it when insflag is off, saving the overwritten
 *     character for undo). Handles ^P (enter a literal control code),
 *     ^N (new line), TAB expansion to spaces, the word wrap at the
 *     right margin (break at the last space; without MRflag) and the
 *     control-character display rules.
 * returns:
 *     Nothing.
 * parameters:
 *     int ch: the keystroke as delivered by key_scan().
 * notes:
 *     The word wrap shares reform()'s break-at-space logic but only
 *     for the freshly typed character; when no space is found nothing
 *     wraps (nowrap). With no right margin (rt_marg = 0) the wrap
 *     never triggers. With a right margin set and the cursor at or
 *     left of it, a TAB press lands only on tab stops strictly
 *     before the margin (at the last such stop, TAB is a no-op) -
 *     a TAB press never lands past the margin; past the margin
 *     tabs behave normally. Control characters count as one column
 *     only when cntlflag is on - otherwise the cursor does not
 *     advance.
 *     A NUL (^P ^@) is rejected: it would break find().
 * ####################################################################### */
void add_text (int ch)
{
	char	*tmp_ptr;

	switch (ch)
	{
	case CNTRL_P:				/* Enter a control char. */
		warning ("^P-");
		ch = (wait_key () & 0x1F);
		if (ch == 0)			/* Reject ^@: a NUL would break find() */
		{
			beep ();
			break;
		}
		if (ch == '\t')
		{
			goto addtab;
		}
		else if (ch != '\n')
		{
			goto addcntl;		/* Add control code or fall through and.. */
		}
		/*FALLTHRU*/
	case CNTRL_N:				/* Insert a new line */
		insert_newline ();
		break;

	case '\t':					/* TAB */
		addtab:
		if (gap_beg + 1 < gap_end)
		{
			int	cap;		/* The last tab stop before the margin */

			/* With a right margin set and the cursor at or
			 * left of it, TAB jumps only to tab stops
			 * strictly before the margin - a TAB press can
			 * never land past the margin (WordStar), and at
			 * the last such stop TAB is a no-op. Past the
			 * margin (the overflow region), tabs behave
			 * normally; with no margin there is no cap. */
			if (rt_marg > 0 && txt_y <= rt_marg)
			{
				cap = 1 + (rt_marg - 2) / tabdef * tabdef;
				if (txt_y >= cap)
				{
					break;		/* Capped: no-op */
				}
			}
			*++gap_beg = ch;
			if (!insflag && (gap_end < txt_end) && (*gap_end != '\n'))
			{
				if (!undel_save (gap_end, 1, FORWARD))
				{
					break;
				}
				gap_end++;						/* Overwrite */
			}
			ch = txt_y + tabdef - (txt_y - 1) % tabdef;
			/* Expand TABs on output */
			for ( ; txt_y < ch ; txt_y++)
			{
				out_char (' ');
			}
			disp_mode = dtoeol;
			mod = TRUE;
		}
		else
		{
			tpa_err ();
		}
		break;

	default:					/* Insert printable characters */
		if (isprint (ch))
		addcntl:					/* Sneak a cntl-char in (^P-) */
		{
			if (gap_beg + 2 < gap_end)	/* 1 extra in case of wrap */
			{
				*++gap_beg = ch;
				if (!insflag && (gap_end < txt_end) && (*gap_end != '\n'))
				{
					if (!undel_save (gap_end, 1, FORWARD))
					{
						break;
					}
					gap_end++;						/* Overwrite */
				}
				txt_y++;
				if (!MRflag && rt_marg > 0 && (txt_y > rt_marg))	/* Wordwrap? */
				{
					char	*ind_beg;	/* The line's first byte */
					char	*ind_end;	/* First byte past the indent */
					int		ilen;		/* The indent's length */
					int		shift;		/* Room made: NL + indent, or NL */
					int		k;

					/* The line's leading whitespace run:
					 * it is carried to the continuation
					 * (like the auto-indent) AND is
					 * never a break candidate - breaking
					 * inside it would re-wrap the same
					 * word on every keystroke. */
					ind_beg = start_line (gap_end);
					ind_end = ind_beg;
					while (ind_end < gap_beg &&
						(*ind_end == ' ' || *ind_end == '\t'))
					{
						ind_end++;
					}
					ilen = ind_end - ind_beg;
					txt_ptr = gap_beg;
					while ((*txt_ptr != ' ') &&	/* Find 1st SP or CR */
						(*txt_ptr != '\n') &&
						(txt_ptr > ind_end))
					{
						txt_ptr--;
					}
					if (*txt_ptr == ' ' && txt_ptr > ind_end)
					{
						/* The carry needs the newline plus
						 * the indent bytes of gap room;
						 * paste mode (raw) and a short gap
						 * degrade to the plain break. */
						if (!paste_mode && gap_end - gap_beg > ilen + 1)
						{
							shift = ilen + 1;
						}
						else
						{
							shift = 1;
						}
						tmp_ptr = gap_beg;
						gap_beg += shift;
						while (tmp_ptr > txt_ptr)	/* Shift text */
						{
							*(tmp_ptr + shift) = *tmp_ptr;
							tmp_ptr--;
						}
						*(txt_ptr + 1) = '\n';
						if (shift > 1)			/* The indent carry */
						{
							for (k = 0; k < ilen; k++)
							{
								*(txt_ptr + 2 + k) = *(ind_beg + k);
							}
						}
						txt_x++;
						txt_y = column (gap_end);
						disp_mode = dpage;  /* Redraw screen */
					}
					else
					{
						goto nowrap; 		/* Can't reformat */
					}
				}
				else
				{
					nowrap:
					out_char (ch);
					disp_mode = dtoeol;		/* Redraw rest of line */
				}
				mod = TRUE;
				if (iscntrl (ch))			/* Control chars are special */
				{
					if (cntlflag)			/* Are we showing? */
					{
						disp_mode = dpage;	/* Yes, do page */
					}
					else
					{
						txt_y = column (gap_end);	/* Don't move cursor */
					}
				}
			}
			else
			{
				tpa_err ();	/* Out of space */
			}
		}
		else
		{
			key_err ();		/* Non-printable char. */
		}
		break;
	}
}
/* #######################################################################
 * void del_left (void)
 * purpose:
 *     Delete the character to the LEFT of the cursor (Backspace/Del
 *     keys): grow the gap backwards over it, jumping block markers,
 *     and save the character for undo first.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Adjusts txt_x/txt_y per deleted character type (newline moves
 *     the cursor up a whole line, TAB recomputes the column, plain
 *     character decrements it) and picks dtoeos/dtoeolhc repaint.
 * ####################################################################### */
void del_left (void)
{
	if (gap_beg > txt_beg)
	{
		if (!undel_save (gap_beg, 1, BACKWARD))
		{
			return;
		}
		mod = TRUE;
		if (blk_beg == gap_beg)
		{
			blk_beg--;
		}
		if (blk_end == gap_beg)
		{
			blk_end--;
		}
		gap_beg--;
		switch (*(gap_beg + 1))		/* Character being removed */
		{
		case '\n':
			txt_x--;
			txt_y = column (gap_end);
			disp_mode = dtoeos;
			break;
		case '\t':
			txt_y = column (gap_end);
			disp_mode = dtoeolhc;
			break;
		default:
			txt_y--;
			disp_mode = dtoeolhc;
			break;
		}
	}
}
/* #######################################################################
 * int text_ins (char *ins_beg, char *ins_end, enum directions direction)
 * purpose:
 *     The one insertion primitive: copy the range [ins_beg, ins_end)
 *     into the gap at the cursor. FORWARD inserts after the cursor
 *     (shrinks the gap from gap_end), BACKWARD before it (grows the
 *     text at gap_beg, used for typed text and undo). Checks the gap
 *     space first - FORWARD keeps one byte spare.
 * returns:
 *     1 on success, 0 when the gap has no room (tpa_err() beeped).
 * parameters:
 *     char *ins_beg: first byte of the text to insert.
 *     char *ins_end: one past the last byte to insert.
 *     enum directions direction: BACKWARD (before cursor) or FORWARD
 *     (after cursor).
 * notes:
 *     BACKWARD mode also updates txt_x for newlines inside the text
 *     and recomputes txt_y. Does NOT refresh the screen - the caller
 *     sets disp_mode.
 * ####################################################################### */
int text_ins (char *ins_beg, char *ins_end, enum directions direction)
{
	char		*ti_ptr;
	unsigned	ins_size;

	ins_size = ins_end - ins_beg;			/* Size to insert */

	if (direction == FORWARD)				/* Insert after cursor */
	{
		if ((long) ins_size > gap_end - gap_beg - 1)	/* Space? */
		{
			tpa_err ();
			return (0);
		}
		memcpy (gap_end - ins_size, ins_beg, ins_size);
		gap_end -= ins_size;
	}
	else									/* Insert before cursor */
	{
		if ((long) ins_size > gap_end - gap_beg - 2)	/* Space? */
		{
			tpa_err ();
			return (0);
		}
		memcpy (gap_beg + 1, ins_beg, ins_size);
		gap_beg += ins_size;
		for (ti_ptr = ins_beg ; ti_ptr < ins_end; ti_ptr++)
		{
			if (*ti_ptr == '\n')
			{
				txt_x++;			/* Adjust vertical */
			}
		}
		txt_y = column (gap_end);	/* Adjust horizontal */
	}
	disp_mode = dpage;						/* Redraw page afterwards */
	return (1);
}
