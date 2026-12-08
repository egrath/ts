/* #######################################################################
 * blocks.c - TextStar: block operations.
 * purpose:
 *     The marked-block commands: mark begin/end, hide, move, copy,
 *     delete (block_funcs), the block read/write to files
 *     (readblk/writeblk), the marker clamp and the validity check.
 * notes:
 *     The block markers live in the gap buffer and jump it with
 *     text_move (data.c); blk_clamp keeps them on real text before
 *     any operation.
 * ####################################################################### */

#include "ts.h"

/* #######################################################################
 * void writeblk (void)
 * purpose:
 *     The ^K W "write block" command: prompt for a file name and write
 *     the marked block to it. An existing file is offered as
 *     Overwrite/Append/Quit.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     save() does the writing with mode "wb"/"ab"; nothing happens
 *     when no block is marked.
 * ####################################################################### */
void writeblk (void)
{
	int	c;

	if (prompt_st ("Write block to: ", "", respptr, respsiz) > 0)
	{
		if (blk_beg == (char *) NULL)	/* no block specified */
		{
			return;
		}

		if (fopen (respptr, "rb") == (FILE *) NULL)	/* Exists? */
		{
			save (respptr, "wb");						/* No */
		}
		else
		{
			c = toupper (prompt_key (
				"File exists; O(verwrite)/A(ppend)/Q(uit)? Q\b"));
			if (c == 'A' || c == 'O')
			{
				ts_attr_set (TS_WIN_PROMPT, PROMPT_VIDEO);
		ts_addch (TS_WIN_PROMPT, c);
		ts_refresh (TS_WIN_PROMPT);
			}
			switch (c)
			{
			case 'A':
				save (respptr, "ab"); /* Append block to file */
				break;
			case 'O':				/* Overwrite file */
				save (respptr, "wb");
			}
		}
	}
}
/* #######################################################################
 * void readblk (void)
 * purpose:
 *     The ^K R "read block" command: load a file INTO the text at the
 *     cursor (load() appends at the gap and the gap is then moved to
 *     the insertion point). "error: file not found"/"error: file too big" feedback
 *     as appropriate.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Uses load() like a file open does - the loaded bytes become part
 *     of the edited text, not a separate block.
 * ####################################################################### */
void readblk (void)
{
	int inlines;
	char *tmp_ptr;

	if (prompt_st ("Read block from: ", "", respptr, respsiz) > 0)
	{
		tmp_ptr = gap_beg + 1;
		inlines = load (respptr);
		if (inlines == -1)
		{
			return;					/* File was too large */
		}
		if (inlines)				/* File found */
		{
			txt_ptr = tmp_ptr;
			text_move ();
			mod = TRUE;
			disp_mode = dpage;
		}
		else						/* No file */
		{
			ts_beep ();
			prompt_key ("error: file not found ");
		}
	}
}
/* #######################################################################
 * static int blk_clamp (void)
 * purpose:
 *     Clamp the block markers into the user's text before a block
 *     operation: the sentinel newline at txt_beg and the [EOF] marker
 *     at txt_end are buffer furniture and never block content. An
 *     empty or inverted range after clamping is rejected.
 * returns:
 *     1 when the range is usable, 0 when it is empty (beeped).
 * parameters:
 *     None; reads and fixes blk_beg/blk_end.
 * notes:
 *     Static helper of block_funcs(). The markers can point at the
 *     furniture because ^K B remembers the raw cursor position - a
 *     cursor on the [EOF] line would mark the marker's own byte, and
 *     copying that byte into the text is what duplicated the marker.
 * ####################################################################### */
static int blk_clamp (void)
{
	if (blk_beg < txt_beg + 1)		/* The sentinel is not text */
	{
		blk_beg = txt_beg + 1;
	}
	if (blk_end > txt_end - 1)		/* Neither is the [EOF] marker */
	{
		blk_end = txt_end - 1;
	}
	if (blk_beg > blk_end)
	{
		ts_beep ();
		prompt_key ("error: block range invalid ");
		return (0);
	}
	return (1);
}
/* #######################################################################
 * void block_funcs (int funcno)
 * purpose:
 *     The ^K block operations dispatcher: 1 = begin mark at cursor,
 *     2 = end mark at cursor, 3 = clear markers, 4 = move block to
 *     cursor, 5 = copy block to cursor, 6 = delete block. Move/copy/
 *     delete share one implementation: insert the marked text in
 *     front of the cursor via text_ins (FORWARD), then - for move and
 *     delete - expand the gap backwards over the original text.
 * returns:
 *     Nothing.
 * parameters:
 *     int funcno: which operation, 1..6 (see above).
 * notes:
 *     blk_err() guards the cases; block markers are preserved across
 *     the gap moves (tblk_* temporaries hold the moved block's new
 *     position). Undo: the delete path saves the block first; the
 *     cursor is restored to its pre-operation position.
 * ####################################################################### */
void block_funcs (int funcno)
{
	char	*old_ptr;

	switch (funcno)
	{
	case 1:						/* Begin block */
		/* The mark lies in the user's text: a cursor on the
		 * [EOF] line marks the last text byte - the marker
		 * itself is never block content. */
		blk_beg = (gap_end < txt_end) ? gap_end : txt_end - 1;
		if (blk_beg < txt_beg + 1)
		{
			blk_beg = txt_beg + 1;
		}
		if (blk_end > gap_end)	/* Block ends at/after cursor */
		{
			;					/* Keep the old end */
		}
		else
		{
			blk_end = blk_beg;	/* A one-byte block at the mark */
		}
		disp_mode = dpage;
		break;

	case 2:				/* End block */
		blk_end = gap_beg;
		if ((blk_beg == (char *) NULL) || (gap_beg <= blk_beg))
		{
			blk_beg = blk_end;
		}
		disp_mode = dpage;
		break;

	case 3:				/* Clear block markers */
		blk_beg = blk_end = NULL;
		disp_mode = dpage;
		break;

	case 4:			/* Move (copy then delete) */
	case 5:			/* Copy to in front of cursor */
		if (blk_err (2))				/* In or not marked */
		{
			break;
		}
		if (!blk_clamp ())				/* Clamp into the user's text */
		{
			break;						/* Empty after clamping */
		}
		tblk_end = gap_end - 1;		/* Prepare to move block end (case 4) */
		if (!text_ins (blk_beg, blk_end + 1, FORWARD))
		{
			break;					/* TPA error */
		}
		tblk_beg = gap_end;			/* Prepare to move block begin (case 4) */
		mod = TRUE;
		disp_mode = dpage;
		if (funcno == 5)	/* Quit for "copy block" */
		{
			break;
		}
		/*FALLTHRU*/
	case 6:							/* Delete block */
		if (blk_err (1))				/* Not marked */
		{
			break;
		}
		if (!blk_clamp ())				/* Clamp into the user's text */
		{
			break;						/* Empty after clamping */
		}
		if (blk_beg > gap_end)		/* Preserve cursor location */
		{
			old_ptr = gap_beg + 1;
		}
		else
		{
			old_ptr  = gap_end;
		}

		if (blk_end != gap_beg)		/* Move cursor to block end */
		{
			txt_ptr  = blk_end + 1;
			txt_x   += text_move ();
		}
		if (funcno == 6)			/* If we're erasing.. */
		{
			if (!undel_save (blk_beg, gap_beg - blk_beg + 1, FORWARD))
			{
				goto NoBlockDel;	/* Didn't save, so don't delete */
			}
		}
		/* Expand gap backward to block begin */
		for ( ; gap_beg >= blk_beg ; gap_beg--)
		{
			if (*gap_beg == '\n')
			{
				txt_x--;
			}
		}
		if (funcno == 6)
		{
			blk_beg = blk_end = NULL;
		}
		else
		{
			blk_beg = tblk_beg;		/* Restore markers */
			blk_end = tblk_end;
		}
		mod = TRUE;
		disp_mode = dpage;
		NoBlockDel:
		txt_ptr = old_ptr;			/* Restore cursor */
		txt_x  += text_move ();
		txt_y   = column (gap_end);
		break;
	}
}
