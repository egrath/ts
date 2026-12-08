/* #######################################################################
 * search.c - TextStar: find and replace.
 * purpose:
 *     The search machinery: the forward/backward text scan with the
 *     uppercase-insensitive in-place compare (find), the query-
 *     replace loop (replace), and the commands that drive them
 *     (find_func = ^Q F, repl_func = ^Q A, rep_find = ^L).
 * notes:
 *     The search string lives in the s_str/r_str globals (ts.c);
 *     rep_find repeats the last operation from the cursor.
 * ####################################################################### */

#include "ts.h"

/* #######################################################################
 * int find_func (void)
 * purpose:
 *     The ^Q F "find text" command: prompt for a search string (the
 *     previous one is kept so ^L can repeat it), then run find()
 *     forward from the cursor.
 * returns:
 *     1 when the string was found, 0 on empty input or not found
 *     (with "search text not found" feedback).
 * parameters:
 *     None; works on the global search string s_str/sptr.
 * notes:
 *     Case-independent; repflag = FALSE keeps ^L in "find" mode.
 * ####################################################################### */
int find_func (void)
{
	char	tfindbuf[60];

	strcpy (tfindbuf, sptr);
	if (prompt_st ("Find text: ", "", sptr, s_strsiz) > 0)
	{
		repflag = FALSE;
		txt_ptr = gap_end;
		if (find () == 0)
		{
			not_found ();
			return (0);
		}
		return (1);			/* Found */
	}
	else
	{
		/* Restore previous string, if any */
		strcpy (sptr, tfindbuf);
	}

	return (0);				/* Null response */
}
/* #######################################################################
 * void repl_func (void)
 * purpose:
 *     The ^Q A "change text" command: ask what to find (find_func),
 *     then what to change it into, and loop find()/replace() forward
 *     from the cursor. The replace() Y/N/"*" prompt drives each step.
 * returns:
 *     Nothing.
 * parameters:
 *     None; works on the global search (sptr) and replace (rptr)
 *     strings.
 * notes:
 *     Ends when the string is no longer found, the user aborts, or
 *     the gap runs out of space.
 * ####################################################################### */
void repl_func (void)
{
	if (find_func ())
	{
		repflag = TRUE;
		repkey = 0;
		if (prompt_st ("Change to: ", "", rptr, r_strsiz) < 0)
		{
			return;
		}
		while (find ())
		{
			if (replace () == 0)
			{
				return;
			}
		}
	}
}
/* #######################################################################
 * int find (void)
 * purpose:
 *     Case-independent forward search for the global search string
 *     (sptr) from txt_ptr: for each candidate position, compare the
 *     bytes in place - uppercased on the fly - against the pre-
 *     uppercased search string, aborting at the first mismatching
 *     byte. On a match the cursor (gap) is moved there.
 * returns:
 *     1 when found (cursor on the match, disp_mode = dpages to center
 *     it), 0 when the end of the text is reached.
 * parameters:
 *     None; txt_ptr is the start position and the search string comes
 *     from sptr.
 * notes:
 *     The compare runs in place: the search string is uppercased ONCE
 *     up front (sup), the text bytes are uppercased individually and
 *     never modified (an older version copied and uppercased the
 *     whole candidate first). The first-char prefilter uses sup[0].
 *     Candidates are bounded by the user's text: a match can neither
 *     reach into the [EOF] marker nor read past the buffer (an older
 *     version read s_strlen bytes unchecked near txt_end). The search
 *     runs forward from the cursor and never crosses the gap.
 * ####################################################################### */
int find (void)
{
	char sup[60];
	int	s_strlen;
	int	k;

	s_strlen = strlen (sptr);
	strcpy (sup, sptr);
	strtoup (sup);

	while (txt_ptr <= txt_end)
	{
		/* The candidate must fit in the user's text: a match near
		 * txt_end would read the [EOF] marker, the padding and -
		 * past them - memory that is not ours. */
		if (txt_end - txt_ptr >= s_strlen &&
			toupper (*txt_ptr) == sup[0]) /* 1st chars match */
		{
			/* In-place case-insensitive compare (the search
			 * string is pre-uppercased): the loop aborts at
			 * the first mismatching byte - no candidate
			 * copy, no full-candidate uppercasing. */
			for (k = 1 ; k < s_strlen &&
				toupper (txt_ptr[k]) == sup[k] ; k++)
			{
				;
			}
			if (k >= s_strlen)
			/* match */
			{
				move_ptr ();
				disp_mode = dpages;	/* Scroll to midscreen */
				return (1);			/* Report success */
			}
		}
		txt_ptr++;
	}
	return (0);			/* report failure */
}
/* #######################################################################
 * int replace (void)
 * purpose:
 *     Replace the found text at the cursor with the replace string
 *     (rptr): delete the old text with del_right() (block-safe), write
 *     the new text into the gap, and adjust txt_x/txt_y for any
 *     newlines the replacement contains. Asks "Change (Y N *)?" per
 *     instance unless the user answered * (change all).
 * returns:
 *     1 when handled (replaced or skipped), 0 when the user aborted
 *     (^U/ESC) or the gap had no room.
 * parameters:
 *     None; uses the global search string (sptr), replace string
 *     (rptr) and repkey.
 * notes:
 *     repkey = '*' skips all further prompts (the ^L global replace).
 *     'N'/RETURN just skips past this instance - RETURN is the
 *     displayed N default, so a session of bare RETURNs changes
 *     nothing.
 * ####################################################################### */
int replace (void)
{
	int strdif, counter;
	char *tmpptr;

	strdif = strlen (rptr) - strlen (sptr);
	if (gap_beg + strdif >= gap_end)
	{
		tpa_err ();
		return (0);
	}
	getrepkey:
	if (repkey != '*')
	{
		ts_attr_set (TS_WIN_STATUS, TS_ATTR_BOLD);
		status (0, "Change (Y/N/*)? N\b", NULL, NULL);
		stat_print (TS_COLS - 12, "^U to abort", NULL, NULL);
		ts_attr_set (TS_WIN_STATUS, TS_ATTR_NORMAL);
		disp_mode = dpages;
		display ();
		txt_ptr = gap_end;	/* restore txt_ptr */
		ts_refresh (TS_WIN_EDIT);	/* show cursor location */
	}
	if (repkey != '*')
	{
		repkey = toupper (wait_key ());
		status_line ();
	}
	switch (repkey)
	{
	case 'N':				/* Skip forwards past instance */
	case '\r':
		for (counter = strlen (sptr) ;
		     (counter > 0) && (txt_ptr < txt_end) ; counter--)
		{
			txt_ptr++;
		}
		move_ptr ();			/* Restore cursor location & block markers */
		break;

	case '*':				/* Perform replace operation */
	case 'Y':
		mod = TRUE;
		for (counter = strlen (sptr) ;
		     counter > 0 ; counter--)	/* Remove old string, */
		{
			del_right ();	  		/* Preserve block markers */
		}
		disp_mode = dpage;				/* Restore from del_right() */
		gap_beg++;
		strcpy (gap_beg, rptr);
		gap_beg += strlen (rptr) - 1;
		txt_ptr = gap_end;
		/* Keep track of line numbers: */
		tmpptr = rptr;
		while ((tmpptr = (char *) strchr (tmpptr, '\n')))	/* Count newlines */
		{
			tmpptr++;
			txt_x++;
		}
		txt_y = column (gap_end);	/* Set cursor column */
		break;

	case ESC:			/* Abort replace operation */
	case CNTRL_U:
		return (0);

	default:			/* Complain if user hits invalid key */
		ts_beep ();
		goto getrepkey;
	}
	return (1);			/* Report success */
}
/* #######################################################################
 * void rep_find (void)
 * purpose:
 *     The ^L "repeat find/replace" command: repeat the last operation
 *     from the cursor. In find mode (repflag = FALSE) search one more
 *     time; in replace mode find the next instance and run replace() -
 *     when the user answered * (change all) earlier, keep replacing
 *     until find() fails.
 * returns:
 *     Nothing.
 * parameters:
 *     None; reads repflag, s_str, rptr, repkey.
 * notes:
 *     In find mode the search starts AFTER the cursor (gap_end + 1)
 *     so the same match is not found again.
 * ####################################################################### */
void rep_find (void)
{
	if (strlen (s_str) > 0)
	{
		repkey = 0;
		if (repflag)			/* if we are replacing */
		{
			txt_ptr = gap_end;	/* start at cursor location */
		}
		else
		{
			txt_ptr = gap_end + 1;	/* if finding start after cursor */
		}
		if (find ())
		{
			if (repflag)		/* if replacing */
			{
				replace ();
				/* user said global? */
				if (repkey == '*')
				{
					while (find ())
					{
						replace ();
					}
				}
			}
		}
		else
		{
			not_found ();
		}
	}
}
