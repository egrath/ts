/* #######################################################################
 * files.c - TextStar: files, sessions and the shell escape.
 * purpose:
 *     Everything that reaches outside the buffer: save and load with
 *     the line-ending translation and the atomic save (save), the
 *     filename handling (name, save_fname), the session commands
 *     (new_file, save_func = ^K S, quit_func = ^K Q, exit_func =
 *     ^K X, set_file_mode = ^K F), the block-to-file writer's
 *     prompting sibling overwrite_query, and the shell escape
 *     (do_shell, shell_escape).
 * notes:
 *     All file I/O is binary ("rb"/"wb"/"ab") - except VMS reads:
 *     there the DEC C RTL's TEXT mode is the translator that turns
 *     the RMS record formats (variable/VFC record boundaries, the
 *     stream formats' carriage control) into \n-terminated bytes.
 *     The atomic save is UNIX-only (the FAT-safe temp name is a
 *     known gap on DOS).
 * ####################################################################### */

#include "ts.h"

/* #######################################################################
 * void quit_func (void)
 * purpose:
 *     The ^K Q quit command: when the file is modified, ask "abandon?"
 *     first; then exit via edit_exit(0) without saving.
 * returns:
 *     Nothing (returns to caller when the user declines).
 * parameters:
 *     None.
 * ####################################################################### */
void quit_func (void)
{
	if (mod)					/* Ask first if file changed */
	{
		if (abandon () != 'Y')
		{
			return;
		}
	}
	edit_exit (0);
}
/* #######################################################################
 * void save_func (void)
 * purpose:
 *     The ^K S "save and resume" command: write the text (prompting
 *     for a name when there is none) and clear the modified flag.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     mod is only cleared when the save succeeded, so a failed save
 *     keeps protecting the text.
 * ####################################################################### */
void save_func (void)
{
	if (save_fname ())
	{
		mod = FALSE;
	}
}
/* #######################################################################
 * void exit_func (void)
 * purpose:
 *     The ^K X "save and exit" command: save (prompting for a name
 *     when needed) and leave the editor; a declined/failed save keeps
 *     the session open.
 * returns:
 *     Nothing (does not return on a successful save - edit_exit).
 * parameters:
 *     None.
 * ####################################################################### */
void exit_func (void)
{
	if (save_fname ())
	{
		edit_exit (0);
	}
}
/* #######################################################################
 * int del_right (void)
 * purpose:
 *     Delete the character UNDER the cursor (the ^G target): grow the
 *     gap by one byte at gap_end, jumping any block marker out of the
 *     way. Refuses at txt_end - the [EOF] marker itself can never be
 *     deleted. Deleting the newline directly before the marker joins
 *     the last line with the marker line: the marker then trails the
 *     line inline and the file ends without a newline (the same state
 *     as typing text without a trailing RETURN).
 * returns:
 *     1 when a character was deleted, 0 at the end of the text (the
 *     marker is the target).
 * parameters:
 *     None; the cursor is gap_end.
 * notes:
 *     Sets disp_mode: dtoeos when a newline was deleted (rest of the
 *     screen moves up), dtoeolhc otherwise (rest of the line).
 *     reform() deliberately still refuses to join that last newline
 *     away - the reflow is automatic and must not eat a trailing
 *     newline the user typed with RETURN; ^G is an explicit action.
 * ####################################################################### */
int del_right (void)
{
	if (gap_end < txt_end)		/* Can't delete past end of file */
	{
		if (*gap_end == '\n')
		{
			disp_mode = dtoeos;
		}
		else
		{
			disp_mode = dtoeolhc;
		}
		if (blk_beg == gap_end)
		{
			blk_beg++;
		}
		if (blk_end == gap_end)
		{
			blk_end++;
		}
		gap_end++;
		mod = TRUE;
		return (1);
	}
	else
	{
		return (0);
	}
}
/* #######################################################################
 * int name (void)
 * purpose:
 *     Prompt for a file name and make it the editor's file name
 *     (^K N). Only the first whitespace-separated token is taken.
 * returns:
 *     1 when a name was entered and set, 0 on empty input.
 * parameters:
 *     None; reads the response buffer, writes txtname.
 * notes:
 *     Refreshes the status line so the name shows immediately. Sets
 *     name_typed: a user-entered name asks for confirmation at save
 *     time when the file exists (a loaded or already-saved name does
 *     not - see save_fname()).
 * ####################################################################### */
int name (void)
{
	char *tokptr;

	/* Prompt and take first token: */
	if ((prompt_st ("Name file: ", "", respptr, respsiz) > 0) &&
		((tokptr = strtok (respptr, " \t")) != NULLCHARPTR))
	{
		strcpy (txtname, tokptr);
		name_typed = TRUE;	/* A user-entered name: the overwrite
				 * query applies at save time until the
				 * file is saved or reloaded */
		status_line ();
		return (1);
	}
	else
	{
		return (0);	/* Null response */
	}
}
/* #######################################################################
 * long ts_file_size (const char *name)
 * purpose:
 *     The Amiga file probe: the size in bytes, or -1 when the file
 *     does not exist (or cannot be examined). Replaces the stat()
 *     call on the platforms that have it - the vclib carries no
 *     unistd.h or sys/ headers.
 * returns:
 *     The file's byte size, or -1.
 * parameters:
 *     const char *name: the file to examine.
 * notes:
 *     The Amiga-native idiom: Lock() is the existence test (a
 *     failed lock means the name resolves to nothing), Examine()
 *     fills the FileInfoBlock, UnLock() releases. The block is a
 *     local: the routine runs from the main input loop only.
 * ####################################################################### */
#ifdef AMIGA
long ts_file_size (const char *name)
{
	BPTR			lock;
	long			size;
	static struct FileInfoBlock fib;	/* longword-aligned */

	lock = Lock ((STRPTR) name, ACCESS_READ);
	if (lock == (BPTR) 0)
	{
		return (-1);
	}
	if (Examine (lock, &fib) == DOSFALSE)
	{
		UnLock (lock);
		return (-1);
	}
	size = (long) fib.fib_Size;
	UnLock (lock);
	return (size);
}
#endif
/* #######################################################################
 * static char overwrite_query (void)
 * purpose:
 *     Ask whether an existing file may be overwritten (the whole-text
 *     save to a user-entered name - ^K-S/^K-X/^K-D). Prompts "File
 *     exists; Overwrite (Y/N)?", defaulting to N.
 * returns:
 *     'Y' when the user confirmed (uppercased), any other character
 *     (typically N) otherwise.
 * parameters:
 *     None.
 * notes:
 *     Mirrors abandon()'s mechanics: the prompt pre-fills the N
 *     default (N\b) and echoing the confirmed Y keeps the prompt
 *     line honest. writeblk()'s O/A/Q prompt covers the block-write
 *     case; this one covers the whole-text save. The existence test
 *     itself is stat() in save_fname() (main() uses the same call;
 *     writeblk() uses fopen-rb because it needs no size).
 * ####################################################################### */
static char overwrite_query (void)
{
	int	c;

	c = toupper (prompt_key ("File exists; Overwrite (Y/N)? N\b"));
	if (c == 'Y')
	{
		ts_attr_set (TS_WIN_PROMPT, PROMPT_VIDEO);
		ts_addch (TS_WIN_PROMPT, c);
		ts_refresh (TS_WIN_PROMPT);
	}
	return (c);
}
/* #######################################################################
 * int save_fname (void)
 * purpose:
 *     Save the WHOLE text to txtname (prompting for a name first when
 *     there is none). Works by aiming the block markers at the full
 *     text and handing the job to save(), restoring the user's block
 *     markers afterwards - so all of save()'s line-ending logic is
 *     reused.
 * returns:
 *     1 when the file was written, 0 on failure (no name, I/O error,
 *     the user declined the overwrite).
 * parameters:
 *     None.
 * notes:
 *     A user-entered name (typed at the prompt here, or set with
 *     ^K-N) asks "Overwrite?" when the file exists; answering N
 *     saves nothing and keeps the name (the next save asks again).
 *     A successful save clears name_typed: from then on the file is
 *     this session's own, like a loaded one - no further prompts.
 *     A FAILED save leaves name_typed set, so the next save still
 *     asks. The existence test is stat(), as in main().
 * ####################################################################### */
int save_fname (void)
{
	int ioresult;
	char *old_beg, *old_end;
#ifndef AMIGA
	struct stat filestat;
#endif

	if (strlen (txtname) == 0)		/* Have filename? */
	{
		if (!name ())
		{
			return (0);	/* Must have name! */
		}
	}

	/* A user-entered name must not clobber an existing file
	 * without asking: */
#ifdef AMIGA
	if (name_typed && ts_file_size (txtname) >= 0)
#else
	if (name_typed && stat (txtname, &filestat) != -1)
#endif
	{
		if (overwrite_query () != 'Y')
		{
			return (0);	/* N: nothing saved, the name kept */
		}
	}

	/* Set up phony "block" for save() function */

	old_beg = blk_beg;				/* Save block pointers */
	old_end = blk_end;

	if (gap_beg != txt_beg)
	{
		blk_beg = txt_beg + 1;
	}
	else
	{
		blk_beg = gap_end;
	}

	if (gap_end != txt_end)
	{
		blk_end = txt_end - 1;
	}
	else
	{
		blk_end = gap_beg;
	}

	ioresult = save (txtname, "wb");	/* Save "block" */

	blk_beg = old_beg;				/* Restore block pointers */
	blk_end = old_end;

	if (ioresult)
	{
		name_typed = FALSE;	/* The save establishes the file */
	}

	return ioresult;
}
/* #######################################################################
 * void new_file (void)
 * purpose:
 *     The ^K L "load new file" command: ask about modified text
 *     (abandon), prompt for a file name and re-run the whole session
 *     setup (edit_init).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     edit_init() handles allocation, loading and the "new file"
 *     warning; this command only guards and feeds it.
 * ####################################################################### */
void new_file (void)
{
	if (mod)
	{
		if (abandon () != 'Y')
		{
			return;
		}
	}
	if (prompt_st ("Load file: ", "", respptr, respsiz) > 0)
	{
		edit_init (response);
		/*		disp_mode = dpage;*/
	}
}
/* #######################################################################
 * int save (char *s_name, char *s_type)
 * purpose:
 *     Write the marked block to a file: open it in the given mode,
 *     walk the buffer from blk_beg to blk_end (jumping the gap) and
 *     write every byte, translating newlines per filemode (LF for
 *     Unix, CRLF for MSDOS, CR for Macintosh - the buffer always holds
 *     LF internally). Checks ferror/fclose so a disk-full cannot pass
 *     as success.
 * returns:
 *     1 on success, 0 on any error (no name, open failed, write/
 *     close failed) - with feedback on the prompt line.
 * parameters:
 *     char *s_name: the destination file name.
 *     char *s_type: the fopen mode - "wb", "ab" (callers always use
 *     binary modes so DOS does not double-translate CRLF).
 * notes:
 *     All file I/O goes through here (whole-text saves aim the block
 *     markers at the full text first). Overwrite saves ("wb") are
 *     ATOMIC on UNIX: the text goes to "<name>.ts<pid>" first and is
 *     renamed over the destination only after a clean close - a
 *     disk-full mid-write leaves the original untouched. DOS writes
 *     directly (the temp name is not a legal FAT 8.3 filename).
 *     Appends write directly on every platform.
 *     Only 7-bit text: the buffer never holds bytes >= 0x80.
 * ####################################################################### */
int save (char *s_name, char *s_type)
{
	FILE	*s_file;
	char	*ptr;
	char	xbuf[2048];			/* Translated chunk (newlines expand) */
	int		out;				/* Bytes in xbuf */
	int		ioerr;
#ifdef UNIX
	int		atomic;				/* Temp file, then rename */
	char	tmpname[TXTNAME_SIZE + 16];
#endif

	/* This should never happen: */
	if (strlen (s_name) == 0)
	{
		ts_beep ();
		prompt_key ("error: no name given ");
		return (0);
	}

	status (0, "writing file \"%s\" ...", s_name, NULL);

	/* Overwrite saves go to a temp file first: a disk-full or any
	 * other write error then leaves the original untouched. Appends
	 * cannot be made atomic this way and write directly.
	 * UNIX only: the "<name>.ts<pid>" temp name is not a legal FAT
	 * 8.3 filename, so DOS writes to the destination directly. */
#ifdef UNIX
	atomic = (strcmp (s_type, "wb") == 0);
	if (atomic && strlen (s_name) + 24 <= (int) sizeof (tmpname))
	{
		sprintf (tmpname, "%s.ts%ld", s_name, (long) getpid ());
		s_file = fopen (tmpname, s_type);
	}
	else
	{
		atomic = 0;
		s_file = fopen (s_name, s_type);
	}
#else
#ifdef VMS
	/* Pin the record format at create: the DEC C RTL's documented
	 * trailing-attribute extension, hardware-verified by the
	 * create matrix (TSOUT_2.DAT: Stream_LF + carriage-return
	 * carriage control). The plain default creates the same
	 * format, but a new version of an existing file INHERITS the
	 * old file's record format unless specified - saving over a
	 * variable-format name would stay variable. Compiles only on
	 * the target: the host stdio.h prototypes the 2-argument ANSI
	 * fopen, so the vmscheck gate defines VMS_HOST_GATE and its
	 * copy degenerates to the plain form - the mechanism is
	 * verified on the VAX, not by the gate. (open() + the same
	 * attributes also pins the format - TSOUT_3/4 - but its
	 * fdopen() wrap returns NULL on DEC C 6.4, which is what broke
	 * the first attempt.) */
#ifdef VMS_HOST_GATE
	s_file = fopen (s_name, s_type);
#else
	s_file = fopen (s_name, s_type, "rfm=stmlf", "rat=cr");
#endif
#else
	s_file = fopen (s_name, s_type);
#endif
#endif
	if (s_file == (FILE *) NULL)
	{
		ts_beep ();
		prompt_key ("error: failed to write to file ");
		status_line ();	/* restore */
		return (0);
	}
	ptr = blk_beg;
	out = 0;
	while (ptr <= blk_end)
	{
		if (*ptr == '\n')				/* May have to xlate */
		{
			if (filemode != MODE_UNIX)
			{
				xbuf[out++] = '\r';
			}
			if (filemode != MODE_MACINTOSH)	/* \r for MACINTOSH,			*/
			{
				xbuf[out++] = '\n';		/* \n for Unix, \r\n for MSDOS	*/
			}
		}
		else
		{
			xbuf[out++] = *ptr;
		}
		if (ptr == gap_beg)
		{
			ptr = gap_end;
		}
		else
		{
			ptr++;
		}
		if (out >= (int) sizeof (xbuf) - 2)	/* Flush; a byte expands to 2 */
		{
			fwrite (xbuf, 1, (size_t) out, s_file);
			out = 0;
		}
	}
	if (out > 0)
	{
		fwrite (xbuf, 1, (size_t) out, s_file);
	}
	ioerr = ferror (s_file) != 0;
	if (fclose (s_file) != 0)		/* Always close - also on error */
	{
		ioerr = 1;
	}
	if (ioerr)
	{
		ts_beep ();
		prompt_key ("error: failed to write to file ");
#ifdef UNIX
		if (atomic)
		{
			remove (tmpname);	/* The original is untouched */
		}
#endif
		status_line ();	/* Restore */
		return (0);
	}
#ifdef UNIX
	if (atomic)
	{
		struct stat	st;

		/* Preserve the destination's file mode across the rename:
		 * the temp file was created with the umask default
		 * (typically 644) - the swap would drop the execute bit
		 * on scripts. The mode goes onto the temp file BEFORE
		 * the swap, so the destination never exists in a wrong
		 * state. A stat failure means the file is new: the
		 * default mode applies. */
		if (stat (s_name, &st) == 0)
		{
			chmod (tmpname, st.st_mode & 07777);
		}
		if (rename (tmpname, s_name) != 0)
		{
			remove (tmpname);
			ts_beep ();
			prompt_key ("error: failed to rename file ");
			status_line ();
			return (0);
		}
	}
#endif
	status_line ();	/* Restore */
	return (1);
}
/* #######################################################################
 * long text_file_len (char *l_name)
 * purpose:
 *     Measure a file's TEXT-MODE byte stream: open with "r" (no "b")
 *     and count the bytes until EOF. On VMS this is the length of the
 *     stream the DEC C RTL hands over AFTER translating the RMS
 *     record formats (variable/VFC record boundaries and the stream
 *     formats' carriage control become line breaks) - the physical
 *     file size from stat() says nothing about it. The raw stream
 *     count is an upper bound for what load() stores: its
 *     translation only ever shrinks (\r\n and a lone \r become \n,
 *     NULs are dropped).
 * returns:
 *     The stream length in bytes, or -1 when the file could not be
 *     opened.
 * parameters:
 *     char *l_name: the file to measure.
 * notes:
 *     VMS calls this for the buffer sizing (edit_init); elsewhere it
 *     is plain unused portable C (on POSIX "r" and "rb" are the same
 *     read). The file is read once here and once by load(); a file
 *     that changes in between falls to load()'s gap check
 *     ("error: file too big", nothing kept).
 * ####################################################################### */
long text_file_len (char *l_name)
{
	FILE	*l_file;
	char	inbuf[2048];
	size_t	got;
	long	total;

	if ((l_file = fopen (l_name, "r")) == (FILE *) NULL)
	{
		return (-1);
	}
	total = 0;
	while ((got = fread (inbuf, 1, sizeof (inbuf), l_file)) > 0)
	{
		total += (long) got;
	}
	if (ferror (l_file))			/* Read error, not clean EOF */
	{
		fclose (l_file);
		return (-1);
	}
	fclose (l_file);
	return (total);
}
/* #######################################################################
 * int load (char *l_name)
 * purpose:
 *     Read a file into the gap (appending at gap_beg), detecting its
 *     line-ending style on the fly: CRLF -> MODE_MSDOS, lone CR ->
 *     MODE_MACINTOSH, no CR -> MODE_UNIX. All endings are normalized
 *     to LF in the buffer; NUL bytes and high bits are stripped (the
 *     editor is 7-bit). On the first load of a session (and when no
 *     -d/-m/-u option was given) the detected mode becomes filemode -
 *     but only when the file actually contains line endings: a 0-byte
 *     or terminator-less file keeps the current mode (the detection
 *     has nothing to go on).
 * returns:
 *     The number of lines loaded (j); 0 when the file could not be
 *     opened; -1 when the file does not fit the gap (nothing kept).
 * parameters:
 *     char *l_name: the file to read.
 * notes:
 *     Used by edit_init() (initial load) and readblk() (insert at
 *     cursor). The gap-shrinking insert checks the space per byte and
 *     rewinds cleanly on overflow.
 *     VMS: the file is opened in TEXT mode - the DEC C RTL
 *     translates the RMS record formats (variable/VFC record
 *     boundaries, the stream formats' carriage control) into
 *     \n-terminated bytes; a variable-length file therefore loads
 *     with line breaks, and a non-Stream_LF file is CONVERTED on
 *     save (saves create Stream_LF with carriage-return carriage
 *     control). Other platforms open binary ("rb"), which is the
 *     same read on POSIX.
 * ####################################################################### */
int load (char *l_name)
{
	FILE	*l_file;
	int		c;
	int		j;
	int		i;
	int		endings = 0;		/* Any '\r'/'\n' seen in the file */
	enum filemodes mode = MODE_UNIX;
	char	*old_beg;
	char	inbuf[2048];
	size_t	got;

#ifdef VMS
	/* Text mode ("r", no "b"): the DEC C RTL translates the RMS
	 * record formats - variable-length and VFC record boundaries,
	 * and the stream formats' carriage control - into
	 * \n-terminated bytes. Binary mode would hand over raw record
	 * data with NO boundaries: variable-length text files loaded
	 * as one long line. The translate loop below normalizes every
	 * ending to LF either way. */
	if ((l_file = fopen (l_name, "r")) == (FILE *) NULL)
#else
	if ((l_file = fopen (l_name, "rb")) == (FILE *) NULL)
#endif
	{
		return (0);
	}

	status (0, "loading file \"%s\" ...", l_name, NULL);
	j = 1;
	old_beg = gap_beg;
	while ((got = fread (inbuf, 1, sizeof (inbuf), l_file)) > 0)
	{
		for (i = 0; i < (int) got; i++)
		{
			c = inbuf[i] & 0x7F;	/* strip high bits */
			if (c == 0)				/* Remove NULLs */
			{
				continue;
			}
			if (c == '\n' || c == '\r')
			{
				endings = 1;		/* Something to detect */
			}
			if (gap_beg + 1 >= gap_end)
			{
				ts_beep ();
				prompt_key ("error: file too big ");
				gap_beg = old_beg;
				fclose (l_file);
				status_line ();
				return (-1);
			}
			*(gap_beg + 1) = c;		/* do_alloc() sets initial gap_beg to \n */
			if (*gap_beg == '\r')	/* Previous was \r */
			{
				*gap_beg = '\n';	/* Xlate \r to \n and \r\n to \n\n */
				if (c == '\n')		/* Hit a \r\n */
				{
					mode = MODE_MSDOS;
					gap_beg--;		/* Avoid \n\n */
				}
				else				/* Hit text\rtext */
				{
					mode = MODE_MACINTOSH;
				}
			}
			if (*gap_beg == '\n')
			{
				j++;
			}
			gap_beg++;
		}
	}
	if (*gap_beg == '\r')
	{
		*gap_beg = '\n';
	}
	if (ferror (l_file))			/* Read error, not clean EOF */
	{
		ts_beep ();
		prompt_key ("error: failed to read from file ");
		gap_beg = old_beg;			/* Keep nothing of a partial read */
		fclose (l_file);
		status_line ();
		return (-1);
	}
	if (autofilemode && endings)	/* Options override; a file with
					 * no line endings at all (0 bytes,
					 * text without a terminator) keeps
					 * the current mode */
	{
		filemode = mode;		/* ..else autodetect	*/
	}
	else
	{
		autofilemode = 1;		/* Only masked 1st time */
	}
	fclose (l_file);
	status_line ();
	return (j);
}
/* #######################################################################
 * void set_file_mode (void)
 * purpose:
 *     The ^K F "change file mode" command: prompt U/D/M and set
 *     filemode (Unix / MSDOS / Macintosh line endings for save()).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Also clears autofilemode - once the user picks a mode manually,
 *     the load-time autodetection must not override it.
 * ####################################################################### */
void set_file_mode (void)
{
	int	keyin;

	keyin = toupper (prompt_key ("File mode: Unix, MSDOS, or Macintosh (U/D/M)? "));
	switch (keyin)
	{
	case 'U':
		filemode = MODE_UNIX;
		autofilemode = 0;
		break;
	case 'D':
		filemode = MODE_MSDOS;
		autofilemode = 0;
		break;
	case 'M':
		filemode = MODE_MACINTOSH;
		autofilemode = 0;
		break;
	case ' ':
		break;
	default :
		ts_beep ();
		break;
	}
}
/* #######################################################################
 * static int shell_escape (char *dst, int dstsize, char *src)
 * purpose:
 *     Copy src to dst, escaping double quotes with backslashes, so the
 *     result survives being embedded inside "quotes" when do_shell()
 *     builds its "shell -c command" string.
 * returns:
 *     The number of bytes written (without the NUL), or -1 when src
 *     does not fit dstsize (dst is then left untouched).
 * parameters:
 *     char *dst: output buffer.
 *     int dstsize: its capacity, including room for the terminator.
 *     char *src: the user's command.
 * notes:
 *     Static helper of do_shell(). $ and ` are deliberately NOT
 *     escaped - the user is expected to want their shell expansion.
 * ####################################################################### */
static int shell_escape (char *dst, int dstsize, char *src)
{
	int	need;
	char	*p;

	need = 0;
	for (p = src; *p != '\0'; p++)
	{
		need += (*p == '"') ? 2 : 1;
	}
	if (need >= dstsize)
	{
		return (-1);
	}
	for (p = src; *p != '\0'; p++)
	{
		if (*p == '"')
		{
			*dst++ = '\\';
		}
		*dst++ = *p;
	}
	*dst = '\0';
	return (need);
}
/* -----------------------------------------------
 * Execute shell command(s)
 * NOTES: - Imported (">") text will terminate at main text buffer overflow.
 *        - Imported text lines will be truncated after 1023 characters each.
 */
/* #######################################################################
 * void do_shell (void)
 * purpose:
 *     The ^K ! shell escape: prompt for a command (empty = $SHELL on
 *     UNIX, COMSPEC on DOS), leave curses screen mode, run the command
 *     via system() with STDIN/STDOUT redirected through the terminal
 *     (on UNIX the "> file" import form is read back via popen and
 *     inserted at the cursor, truncated to 1023 bytes per line), then
 *     wait for ENTER and rebuild the editing session windows.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The windows are destroyed and recreated (like toggle_help) so
 *     the shell has the whole screen. Imported text is bounded by the
 *     remaining gap space.
 * ####################################################################### */
void do_shell (void)
{
	int		result;
	char	commands[256];
#ifdef UNIX
	char	pipebuf[1024];
	FILE	*fileptr;
	int		importflag;
#endif
	char	*usershell;

#ifdef UNIX
	usershell = getenv ("SHELL");
#else
	usershell = getenv ("COMSPEC");
#endif

	if (usershell == (char *) NULL)
	{
		usershell = "";
	}

	/* Buffer space check: the shell name must leave room for the
	 * command build (" -c \"" + quotes + terminator). */
	if (strlen (usershell) + 8 > sizeof (commands))
	{
		prompt_key ("error: command too long to execute ");
		return;
	}

	ts_attr_set (TS_WIN_EDIT, STATUS_VIDEO | TS_ATTR_BOLD);
	ts_set_cursor (TS_WIN_EDIT, 1, 0);
	ts_clrtoeol (TS_WIN_EDIT);
#ifdef UNIX
	ts_addstr (TS_WIN_EDIT, "Hit ENTER for interactive shell, append \">\" for shell input");
#else
	ts_addstr (TS_WIN_EDIT, "Hit ENTER for interactive shell");
#endif
	ts_refresh (TS_WIN_EDIT);
	ts_attr_set (TS_WIN_EDIT, TS_ATTR_NORMAL);
	disp_mode = dpage;

	result = prompt_st ("Shell command: ", "", respptr, respsiz);
	if (result < 0)
	{
		return;		/* Abort */
	}

#ifdef UNIX
	/* If the last character is ">", import the command's output: */
	importflag = 0;
	if (strlen (respptr) > 0 &&
		respptr[strlen (respptr) - 1] == '>')
	{
		importflag = 1;
		respptr[strlen (respptr) - 1] = '\0';	/* Drop the ">" */
	}
#endif

	/* If $SHELL defined, use it; */
	/*  otherwise, pass command line to "sh": */
	if (strlen (usershell) && strlen (respptr))
	{
		/* Have $SHELL & response: build
		 * usershell -c "response" (quotes escaped). */
		if ((int) (strlen (usershell) + 2 * strlen (respptr) + 8)
			> (int) sizeof (commands))
		{
			prompt_key ("error: command too long ");
			return;
		}
		strcpy (commands, usershell);
		strcat (commands, " -c \"");
		shell_escape (commands + strlen (commands),
			(int) sizeof (commands) - (int) strlen (commands) - 2,
			respptr);
		strcat (commands, "\"");
	}
	else if (strlen (usershell))
	{
		/* Have $SHELL, no response */
		strcpy (commands, usershell);
	}
	else if (strlen (respptr))
	{
		/* Have response only */
		if (shell_escape (commands, (int) sizeof (commands), respptr) < 0)
		{
			prompt_key ("error: command too long ");
			return;
		}
	}
	else
	{
		/* No $SHELL, no response */
#ifdef UNIX
		strcpy (commands, "/bin/sh");
#else
		strcpy (commands, "command.com");
#endif
	}

#ifdef UNIX
	setuid (getuid ());	/* Set to real uid, gid */
	setgid (getgid ());
#endif

	/* If last character is ">" ... */
#ifdef UNIX
	if (importflag)
	{
		if ((fileptr = (FILE *) popen (commands, "r")) != NULL)
		{
			while ((fgets (pipebuf, 1023, fileptr)) != NULL)
			{
				if (text_ins (pipebuf, pipebuf + strlen (pipebuf), BACKWARD) == 0)
				{
					pclose (fileptr);
					return;
				}
				else
				{
					mod = 1;
				}
			}
		}
		else
		{
			prompt_key ("error: failed to open shell ");
		}
	}
	else
#endif
	{
		ts_term_done ();

		fputs ("\n\n", stderr);
		if (strlen (respptr) == 0)
		{
			fputs (" Type \"exit\" to return to TextStar.\n\n", stderr);
		}

		system (commands);	/* Shell out */

#ifdef UNIX
		setuid (geteuid ());	/* Restore effective uid, gid */
		setgid (getegid ());
#endif

		if (strlen (respptr))
		{
			fputs (" Press ENTER to return to TextStar: ", stderr);
			fgets (commands, 255, stdin);
		}
		ts_term_recover ();	/* Re-enter the backend after the
					 * spawn (a no-op where curses
					 * re-enters at the next refresh) */
		status_line ();		/* The fresh status display is
					 * blank - paint the whole line
					 * now (the edit text follows
					 * via disp_mode = dpage) */
		display_invalidate ();	/* The change trackers remember
					 * the pre-spawn paint: force the
					 * ruler and the fragments once */
	}
}

