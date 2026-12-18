/* #######################################################################
 * data.c - TextStar gap-buffer primitives.
 * purpose:
 *     The low-level text machinery: locate line starts/ends around the
 *     gap (start_line/next_line/new_line), translate buffer positions
 *     to screen columns and back (column/line_y), move the gap to the
 *     cursor (text_move), and move the cursor up/down (move_y/move_x).
 *     Also the undo stack (undel/undel_save) and small text utilities.
 * notes:
 *     A cursor position IS the gap: the text before the cursor ends at
 *     gap_beg, the text after the cursor starts at gap_end. Routines
 *     here set txt_ptr to a desired position and call text_move(),
 *     which shifts bytes across the gap one at a time while keeping
 *     the block markers (blk_beg/blk_end/tblk_beg/tblk_end) from being
 *     swallowed by it. txt_x/txt_y track the cursor's line/column.
 * ####################################################################### */

#include "ts.h"

/* #######################################################################
 * char * start_line (char *line)
 * purpose:
 *     Find the first character of the line that "line" points into,
 *     walking backwards over the gap.
 * returns:
 *     Pointer to the first character of that line (gap_end when the
 *     line starts in the text after the gap).
 * parameters:
 *     char *line: a pointer somewhere into the buffer (either side of
 *     the gap).
 * notes:
 *     Relies on txt_beg holding a newline as the backward scan's
 *     stopper; jumps from gap_beg to gap_end (and back) to cross the
 *     gap instead of walking through it.
 * ####################################################################### */
char * start_line (char *line)
{
	if (line == gap_end)		/* Look at previous char */
	{
		line = gap_beg;
	}
	else
	{
		line--;
	}
	while (*line != '\n')
	{
		if (line != gap_end)
		{
			line--;
		}
		else
		{
			line = gap_beg;
		}
	}
	if (line == gap_beg)
	{
		return (gap_end);
	}
	else
	{
		return (++line);
	}
}
/* #######################################################################
 * char * next_line (char *line)
 * purpose:
 *     Find the first character of the line FOLLOWING the line that
 *     "line" points into, walking forward over the gap. Mirror image
 *     of start_line().
 * returns:
 *     Pointer to the first character of the next line (gap_end when
 *     that line starts in the text after the gap, or at the end of
 *     the text).
 * parameters:
 *     char *line: a pointer somewhere into the buffer.
 * notes:
 *     Walks forward to the next newline, jumping the gap via
 *     gap_beg/gap_end as needed.
 * ####################################################################### */
char * next_line (char *line)
{
	if (line == gap_beg)		/* Look at previous char */
	{
		line = gap_end;
	}
	else
	{
		line++;
	}

	while (*line != '\n')
	{
		if (line >= txt_end)		/* The [EOF] marker: no next line */
		{
			return (txt_end);	/* The marker row is the last */
		}
		if (line != gap_beg)
		{
			line++;
		}
		else
		{
			line = gap_end;
		}
	}

	if (line == gap_beg)
	{
		return (gap_end);
	}
	else
	{
		return (++line);
	}
}
/* #######################################################################
 * int new_line (int ntime)
 * purpose:
 *     Search for the ntime'th start of line, counting from the cursor
 *     position (gap_end): 0 = start of the present line, +n = the
 *     n'th line forward, -n = the n'th line backward. Leaves txt_ptr
 *     on the line start found (or at txt_end when the text ran out).
 * returns:
 *     The actual number of line shifts performed - callers use this
 *     to detect hitting the top or bottom of the text.
 * parameters:
 *     int ntime: signed line count to move by.
 * notes:
 *     Used by display()/move_x() to walk lines without moving the
 *     gap; the caller decides whether to follow with text_move().
 * ####################################################################### */
int new_line (int ntime)
{
	int i;

	if (ntime <= 0)
	{
		i = 1;
		txt_ptr = gap_beg;
		if (*txt_ptr == '\n')
		{
			i = 0;
			if ((ntime == 0) || (txt_ptr <= txt_beg))
			{
				txt_ptr = gap_end;
				return (0);
			}
			txt_ptr--;
		}
		for ( ; i > ntime; i--, txt_ptr--)
		{
			while (*txt_ptr != '\n')
			{
				txt_ptr--;
			}
			if (txt_ptr <= txt_beg)
			{
				txt_ptr = txt_beg + 1;
				return (i - 1);
			}
		}
		txt_ptr += 2;
		return (i);
	}
	else
	{
		/* ntime > 0 */
		txt_ptr = gap_end;
		for (i = 0 ; i < ntime ; i++, txt_ptr++)
		{
			while (*txt_ptr != '\n')
			{
				if (txt_ptr >= txt_end)
				{
					txt_ptr = txt_end;
					return (i);
				}
				txt_ptr++;
			}
		}
		return (i);
	}
}
/* #######################################################################
 * int column (char *line)
 * purpose:
 *     Translate a buffer position into a screen column number,
 *     counting from the start of that position's line: TABs advance
 *     to the next tab stop (tabdef wide), printable characters count
 *     one, and control characters count one only when cntlflag is set
 *     (they are invisible otherwise).
 * returns:
 *     The screen column (1-based) of position "line" on its line.
 * parameters:
 *     char *line: a buffer position (either side of the gap).
 * notes:
 *     Leaves txt_ptr at "line". The gap is skipped transparently
 *     while counting.
 * ####################################################################### */
int column (char *line)
{
	int i;

	txt_ptr = start_line (line);
	i = 1;
	while (txt_ptr < line)
	{
		if (*txt_ptr == '\t')
		{
			i = i - (i-1) % tabdef + tabdef;
		}
		else if (isprint (*txt_ptr))
		{
			i++;
		}
		else if (cntlflag)
		{
			i++;
		}
		if ((txt_ptr >= gap_beg) && (txt_ptr < gap_end))
		{
			txt_ptr = gap_end;
		}
		else
		{
			txt_ptr++;
		}
	}
	return (i);
}
/* #######################################################################
 * static int count_lf (char *from, long n)
 * purpose:
 *     Count the newlines in the byte range [from, from + n). Used by
 *     text_move() to keep the cursor's line number in sync across a
 *     batch gap move.
 * returns:
 *     The number of '\n' bytes in the range.
 * parameters:
 *     char *from: first byte of the range.
 *     long n: the range length in bytes.
 * notes:
 *     Uses memchr() so the scan runs at library speed.
 * ####################################################################### */
static int count_lf (char *from, long n)
{
	int		count;
	char	*end;
	char	*p;

	count = 0;
	end = from + n;
	p = from;
	while (p < end)
	{
		p = memchr (p, '\n', (size_t) (end - p));
		if (p == NULL)
		{
			break;
		}
		count++;
		p++;
	}
	return (count);
}
/* #######################################################################
 * static char * jumpmark_fwd (char *mark, long n, char *gbeg, char *gend)
 * purpose:
 *     Batch form of text_move()'s forward block-marker jump: a marker
 *     that the gap's top edge passes (mark in [gend - n, gend)) follows
 *     its byte to the destination side of the gap, exactly as the old
 *     byte-at-a-time loop did ("blk = gap_beg + 1" at that step).
 * returns:
 *     The marker's new position (unchanged when outside the moved span).
 * parameters:
 *     char *mark: the block marker to fix.
 *     long n: the number of bytes moved.
 *     char *gbeg: gap_beg AFTER the move.
 *     char *gend: gap_end AFTER the move.
 * notes:
 *     Static helper of text_move(); see jumpmark_bwd() for the mirror.
 * ####################################################################### */
static char * jumpmark_fwd (char *mark, long n, char *gbeg, char *gend)
{
	if (mark >= gend - n && mark < gend)
	{
		mark = gbeg + 1 + (mark - gend);
	}
	return (mark);
}
/* #######################################################################
 * static char * jumpmark_bwd (char *mark, long n, char *gbeg, char *gend)
 * purpose:
 *     Batch form of text_move()'s backward block-marker jump: a marker
 *     that the gap's bottom edge passes (mark in (gbeg, gbeg + n])
 *     follows its byte to the destination side of the gap, exactly as
 *     the old byte-at-a-time loop did ("blk = gap_end - 1" at that step).
 * returns:
 *     The marker's new position (unchanged when outside the moved span).
 * parameters:
 *     char *mark: the block marker to fix.
 *     long n: the number of bytes moved.
 *     char *gbeg: gap_beg AFTER the move.
 *     char *gend: gap_end AFTER the move.
 * notes:
 *     Static helper of text_move(); see jumpmark_fwd() for the mirror.
 * ####################################################################### */
static char * jumpmark_bwd (char *mark, long n, char *gbeg, char *gend)
{
	if (mark > gbeg && mark <= gbeg + n)
	{
		mark = gend + (mark - gbeg) - 1;
	}
	return (mark);
}
/* #######################################################################
 * static void pmarks_reap (char *from, char *to)
 * purpose:
 *     Kill every place marker whose anchored byte lies in the range
 *     [from, to). The markers anchor to a byte, not a position: when
 *     that byte is deleted the marker dies with it. Called from the
 *     undo-save funnel (the deletion primitives' exact doomed range)
 *     and at text_move() entry as the backstop.
 * returns:
 *     Nothing.
 * parameters:
 *     char *from: first byte of the doomed range (inclusive).
 *     char *to: one past the last byte of the doomed range.
 * notes:
 *     The backstop call uses the gap span's interior (gap_beg + 1 up
 *     to gap_end): a live marker never points there - the fixups
 *     keep the markers outside the gap - so a marker found inside is
 *     dead, and must be cleared while it is still detectably in the
 *     gap, before a memmove can shift real text over its address.
 *     ^U restores bytes, never markers.
 * ####################################################################### */
static void pmarks_reap (char *from, char *to)
{
	int	i;

	for (i = 0; i < 10; i++)
	{
		if (pmark[i] != NULL && pmark[i] >= from && pmark[i] < to)
		{
			pmark[i] = NULL;
		}
	}
}
/* #######################################################################
 * int text_move (void)
 * purpose:
 *     Relocate the gap to txt_ptr: shift the bytes between the gap and
 *     txt_ptr to the far side of the gap so that everything from
 *     txt_ptr on sits after the gap. This is how the cursor "moves"
 *     in the gap buffer. Block markers (blk_beg/blk_end/tblk_beg/
 *     tblk_end) that the gap would swallow are jumped to the other
 *     side of the gap, following their byte - and the ten place
 *     markers (pmark[]) ride along the same way. A marker found
 *     inside the gap span on entry is dead (its byte was deleted)
 *     and is reaped before the move.
 * returns:
 *     The change in line number caused by the move: +1 for each
 *     newline shifted into the text before the gap, -1 for each
 *     shifted back. Callers add it to txt_x.
 * parameters:
 *     None; txt_ptr (set by the caller) selects the destination.
 * notes:
 *     Bounded by txt_beg/txt_end - the gap can never be moved onto
 *     the [EOF] marker or before the start of the text. The shift is
 *     one memmove() per direction with a memchr()-based newline count
 *     (count_lf) and the markers fixed up afterwards (jumpmark_fwd/
 *     jumpmark_bwd) - byte-for-byte identical results to the old
 *     per-byte loop, at library speed.
 * ####################################################################### */
int text_move (void)
{
	int delx = 0;
	int i;
	long n;

	/* The place-marker backstop: a marker inside the gap span is
	 * dead - its byte was deleted by a path without a save-and-reap
	 * (replace's bare del_right loop, reform's joins, the block
	 * move's source deletion) - so clear it while it is still
	 * detectably in the gap, before a memmove can shift real text
	 * over its address. */
	pmarks_reap (gap_beg + 1, gap_end);

	/* Forward move */
	n = (txt_ptr < txt_end ? txt_ptr : txt_end) - gap_end;
	if (n > 0)
	{
		memmove (gap_beg + 1, gap_end, (size_t) n);
		delx = count_lf (gap_beg + 1, n);
		gap_beg += n;
		gap_end += n;
		blk_end  = jumpmark_fwd (blk_end,  n, gap_beg, gap_end);
		blk_beg  = jumpmark_fwd (blk_beg,  n, gap_beg, gap_end);
		tblk_end = jumpmark_fwd (tblk_end, n, gap_beg, gap_end);
		tblk_beg = jumpmark_fwd (tblk_beg, n, gap_beg, gap_end);
		/* The place markers ride their bytes across the gap
		 * like the block markers do. */
		for (i = 0; i < 10; i++)
		{
			if (pmark[i] != NULL)
			{
				pmark[i] = jumpmark_fwd (pmark[i], n,
					gap_beg, gap_end);
			}
		}
	}

	/* Backward move - INCLUSIVE of txt_ptr: the loop of the old
	 * byte-at-a-time version copied bytes while gap_beg >= txt_ptr
	 * (and > txt_beg), so a txt_ptr equal to gap_beg still moves one
	 * byte - that is how ^S steps the cursor left. */
	{
		char *target;

		target = (txt_ptr > txt_beg) ? txt_ptr - 1 : txt_beg;
		n = gap_beg - target;
		if (n > 0)
		{
			memmove (gap_end - n, gap_beg - n + 1, (size_t) n);
			delx = -count_lf (gap_end - n, n);
			gap_end -= n;
			gap_beg = target;
			blk_end  = jumpmark_bwd (blk_end,  n, gap_beg, gap_end);
			blk_beg  = jumpmark_bwd (blk_beg,  n, gap_beg, gap_end);
			tblk_end = jumpmark_bwd (tblk_end, n, gap_beg, gap_end);
			tblk_beg = jumpmark_bwd (tblk_beg, n, gap_beg, gap_end);
			/* The place markers ride their bytes across
			 * the gap like the block markers do. */
			for (i = 0; i < 10; i++)
			{
				if (pmark[i] != NULL)
				{
					pmark[i] = jumpmark_bwd (pmark[i],
						n, gap_beg, gap_end);
				}
			}
		}
	}
	return (delx);	/* Return change to line location */
}
/* #######################################################################
 * int line_y (int col)
 * purpose:
 *     Move the cursor horizontally within the current line to screen
 *     column "col" (^Q S/^Q D/arrows all land here): scan the line
 *     from the nearer end, counting TABs to their tab stops and
 *     skipping over a TAB that would land mid-stop. Stops at the end
 *     of the line and - crucially - at txt_end, so the cursor can
 *     never walk behind the [EOF] marker. When the gap already sits
 *     at txt_end (the marker start), the boundary branch returns the
 *     honest column of that position - column(txt_end), the one
 *     after the last text character (the pre-inline-marker model
 *     returned 1, which desynced the rendered cursor from the gap).
 * returns:
 *     The column actually reached (may be less than requested at a
 *     TAB or the line end).
 * parameters:
 *     int col: the desired screen column (1-based; values < 1 count
 *     as 1, so huge values mean "end of line").
 * notes:
 *     If the target column is below the cursor the scan starts at the
 *     line start (start_line), otherwise at the cursor (gap_end).
 *     Moves the gap with text_move() as the last step.
 * ####################################################################### */
int line_y (int col)
{
	char	ii = 0;
	int	i;

	col = max (col, 1);
	if (col < txt_y)
	{
		txt_ptr = start_line (gap_end);
		if (txt_ptr == gap_end)
		{
			return (1);
		}
		i = 1;
	}
	else if (col > txt_y)
	{
		txt_ptr = gap_end;
		i = txt_y;
	}
	else
	{
		return (txt_y);
	}

	/* Do column count from line beginning */
	if (txt_ptr < txt_end)
	{
		/* txt_ptr < txt_end also bounds the loop: the scan must
		 * never walk into the [EOF] marker (e.g. ^Q D on the
		 * marker line) - the cursor stays at the marker start. */
		for ( ; (i < col) && (*txt_ptr != '\n') && (txt_ptr < txt_end) ; txt_ptr++)
		{
			if (*txt_ptr == '\t')
			{
				ii = tabdef - (i-1) % tabdef;
				i  += ii;
			}
			else if (isprint (*txt_ptr))
			{
				i++;
			}
			else if (cntlflag)
			{
				i++;
			}
			if (*txt_ptr != '\t')
			{
				ii = 0;
			}
		}
		if (txt_ptr > txt_end)	/* Belt & braces, like move_y() */
		{
			txt_ptr = txt_end;
		}
		if (i > col)
		{
			col = i - ii;	/* Correct for TAB going over */
			txt_ptr--;
		}
		else
		{
			col = i;
		}
	}
	else
	{
		/* The gap sits at (or past) txt_end - the [EOF] marker's
		 * '['. Since the empty-buffer round the marker trails
		 * the last text line INLINE, so that position's honest
		 * column is the one after the last text character;
		 * column() bounds at txt_end and never enters the
		 * marker. The old col = 1 answer was the pre-round model
		 * (the marker on its own row) and desynced the rendered
		 * cursor from the gap - the ^Q C/^Q D/^Q I boundary bug. */
		col = column (txt_end);
		txt_ptr = txt_end;
	}
	text_move ();
	return (col);
}
/* #######################################################################
 * int move_x (int line_no)
 * purpose:
 *     Move the cursor vertically to line "line_no" while keeping the
 *     horizontal position: remember txt_y, walk to the target line
 *     with new_line(), set txt_y = 1 and move the gap there, then
 *     restore the column with line_y(old_y) - which honours TABs and
 *     short lines on the way.
 * returns:
 *     The line number actually reached (less than requested when the
 *     text ran out at the top or bottom; the bottom clamp is a
 *     no-op - the cursor stays where it was).
 * parameters:
 *     int line_no: the desired text row (1-based).
 * notes:
 *     The column restore is why the cursor "sticks" to its column
 *     when moving through lines with TABs. A downward move that
 *     cannot shift even one line (the cursor already on the last
 *     unterminated line) does not touch the gap at all: moving it
 *     to txt_end would desync the insert position from the
 *     displayed column.
 * ####################################################################### */
int move_x (int line_no)
{
	int old_y;
	int shifted;

	if (line_no == txt_x)
	{
		return (txt_x);
	}
	shifted = new_line ((int) line_no - txt_x);
	if (shifted == 0 && line_no > txt_x)
	{
		/* The Down hit the bottom: the cursor is already on the
		 * last (unterminated) line, and new_line's bound left
		 * txt_ptr at txt_end - the line's END, not the cursor's
		 * position. Moving the gap there put the insert position
		 * directly before the [EOF] marker while txt_y kept
		 * claiming the old column (the status lied, ^G hit the
		 * marker). WordStar semantics: the Down at the last
		 * line is a no-op - the cursor stays exactly where it
		 * was, gap and column both. */
		return (txt_x);
	}
	line_no = txt_x + shifted;
	old_y = txt_y;
	txt_y = 1;
	text_move ();		/* Move text, preserving blocks, etc. */
	txt_y = line_y (old_y);

	return (line_no);
}
/* #######################################################################
 * static char test (char n, enum mvmode mode)
 * purpose:
 *     The stop condition for move_y()'s scan loop. In movechar mode it
 *     simply allows one step. In moveword mode it examines the
 *     characters around txt_ptr: the scan stops when a word begins
 *     here (punctuation/space before a word character).
 * returns:
 *     1 = keep scanning, 0 = stop here.
 * parameters:
 *     char n: 0 on the first step (so a single step always happens in
 *     movechar mode), 1 afterwards.
 *     enum mvmode mode: movechar or moveword.
 * notes:
 *     Static helper of move_y(); reads *txt_ptr and *prevptr, never
 *     moves the gap itself.
 * ####################################################################### */
static char test (char n, enum mvmode mode)
{
	char	*prevptr;		/* Pointer to prev. char */

	if (mode == movechar)	/* Character mode */
	{
		return (n < 1);
	}
	else					/* Word mode */
	{
		prevptr = txt_ptr - 1;
		if ((ispunct (*prevptr) && !ispunct (*txt_ptr) && !isspace (*txt_ptr)) ||
			(isspace (*prevptr) && !isspace (*txt_ptr)))
		{
			return (0);
		}
		else
		{
			return (1);
		}
	}
}
/* #######################################################################
 * int move_y (enum mvdir direction, enum mvmode mode)
 * purpose:
 *     Move the cursor up or down (arrow keys, ^X/^E, word jumps):
 *     scan the text via txt_ptr in the requested direction until
 *     test() says stop, counting newlines to keep txt_x in sync. The
 *     result is clamped to the valid text area - the cursor can never
 *     go before the first line or behind the [EOF] marker - and the
 *     gap is moved to the final position.
 * returns:
 *     The new cursor column (via column(gap_end)).
 * parameters:
 *     enum mvdir direction: moveback (up) or movefwd (down).
 *     enum mvmode mode: movechar (one line) or moveword (one word).
 * notes:
 *     A word starts at a non-space/punctuation character preceded by
 *     one. The backward scan also stops at txt_beg + 1 so the cursor
 *     stays on the first text line. A backward move at the very start
 *     returns early - without it, text_move() would run on the STALE
 *     txt_ptr and teleport the cursor (the ^S-at-top bug).
 * ####################################################################### */
int move_y (enum mvdir direction, enum mvmode mode)
{
	char	n;

	if (direction == moveback)
	{
		if (gap_beg <= txt_beg)	/* No room left: the cursor stays */
		{
			return (column (gap_end));
		}
		n = 1;
		txt_ptr = gap_beg;
		if (*txt_ptr == '\n')
		{
			txt_x--;
		}
		while ((txt_ptr > txt_beg + 1) && test (n, mode))
		{
			txt_ptr--;
			if (*txt_ptr == '\n')
			{
				txt_x--;
			}
		}
	}
	else if (direction == movefwd)
	{
		n = 0;
		txt_ptr = gap_end;
		if (mode == moveword)	/* only look for word above gap_end */
		{
			if (*txt_ptr == '\n')
			{
				txt_x++;
			}
			txt_ptr++;
		}
		while ((txt_ptr < txt_end) && test (n, mode))
		{
			if (*txt_ptr == '\n')
			{
				txt_x++;
			}
			txt_ptr++;
			n = 1;
		}
	}
	if (txt_ptr <= txt_beg)
	{
		if (txt_beg == gap_beg)
		{
			txt_ptr = gap_end;
		}
		else
		{
			txt_ptr = txt_beg + 1;
		}
	}
	else if (txt_ptr > txt_end)
	{
		txt_ptr = txt_end;
	}
	text_move ();
	return (column (gap_end));
}
/* #######################################################################
 * void move_ptr (void)
 * purpose:
 *     Complete a cursor move that left its destination in txt_ptr:
 *     move the gap there (adding the line delta to txt_x) and compute
 *     the new screen column into txt_y. Does nothing when txt_ptr is
 *     outside the text.
 * returns:
 *     Nothing; txt_ptr/txt_x/txt_y are the outputs.
 * parameters:
 *     None; txt_ptr must have been set by the caller.
 * notes:
 *     The standard last step of positioning routines; safe to call
 *     with an unadjusted txt_ptr since out-of-range positions are
 *     ignored.
 * ####################################################################### */
void move_ptr (void)
{
	if (txt_ptr > txt_beg && txt_ptr <= txt_end)
	{
		txt_x += text_move ();
		txt_y = column (gap_end);
	}
}
/* #######################################################################
 * char * strtoup (char *str)
 * purpose:
 *     Convert a string to UPPER case in place. Used on search strings
 *     before the case-insensitive comparison.
 * returns:
 *     The same pointer, for convenience.
 * parameters:
 *     char *str: NUL-terminated string to convert.
 * ####################################################################### */
char * strtoup (char *str)
{
	char	*s;

	s = str;
	while (*s != '\0')
	{
		*s = toupper (*s);
		s++;
	}
	return str;
}
/* #######################################################################
 * char invert (char c)
 * purpose:
 *     Invert the case of an ASCII letter (^^ command); any other
 *     character is returned unchanged.
 * returns:
 *     The case-inverted character, or c unchanged.
 * parameters:
 *     char c: the character to invert.
 * ####################################################################### */
char invert (char c)
{
	if (isupper (c))
	{
		return tolower (c);
	}
	if (islower (c))
	{
		return toupper (c);
	}
	return c;
}
/* #######################################################################
 * int undel (void)
 * purpose:
 *     Undo one deletion: re-insert the most recently saved text from
 *     the undo stack (via text_ins, so it reappears where it was
 *     deleted) and pop that stack entry, freeing its memory. Repeated
 *     calls walk further back in time - the undo stack is a doubly
 *     linked list (undelptr points at the newest entry).
 * returns:
 *     1 if text was restored; 0 when the stack is empty OR when the
 *     insertion failed (no gap space) - a failed entry is kept for a
 *     retry instead of being destroyed with its text.
 * parameters:
 *     None.
 * notes:
 *     edit_init() and edit_exit() release the stack WITHOUT
 *     re-inserting (undo_clear()).
 * ####################################################################### */
int undel (void)
{
	struct undelnode *nodeptr;

	if (undelptr != NULL)
	{
		if (!text_ins (undelptr->text,
			undelptr->text + undelptr->size,
			undelptr->direction))
		{
			/* The gap has no room: keep the entry so the
			 * text is not lost - free space and retry. */
			return (0);
		}
		/* Free previously allocated memory */
		nodeptr	= undelptr;
		undelptr = undelptr->previous;
		free (nodeptr->text);
		free (nodeptr);
		return (1);
	}
	else
	{
		return (0);
	}
}
/* #######################################################################
 * void undo_clear (void)
 * purpose:
 *     Discard the whole undo stack WITHOUT re-inserting the saved
 *     text: free every node's text buffer and the node itself. Used
 *     at session end/start (edit_init/edit_exit) - undel() would
 *     replay the deletions into a buffer that is about to be
 *     discarded or rebuilt.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Sets undelptr to NULL.
 * ####################################################################### */
void undo_clear (void)
{
	struct undelnode *nodeptr;

	while (undelptr != NULL)
	{
		nodeptr = undelptr;
		undelptr = undelptr->previous;
		free (nodeptr->text);
		free (nodeptr);
	}
}
/* #######################################################################
 * int undel_save (char *txt_start, unsigned txt_size, enum directions undel_direction)
 * purpose:
 *     Save text to the undo stack BEFORE it is deleted: copy the range
 *     [txt_start, txt_start + txt_size) into a fresh undelnode and
 *     link it at the end of the doubly linked list. Deletion routines
 *     call this first and only delete when it returns 1.
 * returns:
 *     1 when the text is safely saved (or there was nothing to save),
 *     0 when memory ran out AND the user answered N to the "delete
 *     anyway?" prompt - the caller then aborts the deletion.
 * parameters:
 *     char *txt_start: first byte of the text range to save.
 *     unsigned txt_size: number of bytes to save.
 *     enum directions undel_direction: BACKWARD or FORWARD - which
 *     side of the cursor the text came from, so undel() can put it
 *     back in the right place.
 * notes:
 *     On malloc failure the user is asked whether to delete anyway;
 *     del_line() style callers additionally restore the cursor when
 *     this returns 0. A saved range's place markers are reaped on
 *     success (both the node-linked and the delete-anyway paths) -
 *     the anchored bytes are about to be consumed - and survive a
 *     declined deletion untouched.
 * ####################################################################### */
int undel_save (char *txt_start, unsigned txt_size,
	enum directions undel_direction)
{
	struct undelnode *nodeptr;
	char	*txtptr;
	int	c;

	if (txt_size < 1)
	{
		return (1);
	}

	if (((nodeptr = (struct undelnode *)
			malloc (sizeof (struct undelnode))) != NULL) &&
		((txtptr = malloc (txt_size)) != NULL))
	{
		nodeptr->text = txtptr;
		strncpy (nodeptr->text, txt_start, txt_size);
		nodeptr->size		= txt_size;
		nodeptr->direction	= undel_direction;
		nodeptr->next		= NULL;		/* End of 2x linked list */
		if (undelptr == NULL)			/* Start of 2x linked list */
		{
			nodeptr->previous	= NULL;
		}
		else
		{
			undelptr->next		= nodeptr;
			nodeptr->previous	= undelptr;
		}
		undelptr = nodeptr;
		pmarks_reap (txt_start, txt_start + txt_size);
		return (1);
	}
	else
	{
		free (nodeptr);		/* The text malloc failed; don't leak the node */
		ts_beep ();
		c = toupper (prompt_key ("Can't save text; delete anyway (Y/N)? N\b"));
		if (c == 'Y')
		{
			ts_attr_set (TS_WIN_PROMPT, PROMPT_VIDEO);
			ts_addch (TS_WIN_PROMPT, c);
			ts_refresh (TS_WIN_PROMPT);
			pmarks_reap (txt_start, txt_start + txt_size);
			return (1);
		}
		else
		{
			return (0);
		}
	}
}
