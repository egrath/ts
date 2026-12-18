/* #######################################################################
 * ts.c - TextStar: program startup and teardown.
 * purpose:
 *     Defines every global variable of the editor and holds the program
 *     entry point: command-line parsing, curses setup, text-buffer
 *     allocation (do_alloc), file loading (edit_init) and the main edit
 *     loop, which alternates between display() and key_scan() forever.
 * notes:
 *     The other files: data.c holds the gap-buffer primitives, display.c
 *     all curses output, funcs.c the editor commands and command.c the
 *     key dispatch. See ts.h for the gap-buffer layout.
 * ####################################################################### */

#include "version.h"
#include "ts.h"

#define EXTRAMEM 100000L		/* Extra memory to allocate at	*/
								/*  startup time		*/

/* ========= GLOBAL VARIABLES =========== */

int	repkey;						/* Response to Replace query */

int	tabdef = TABDEF;			/* Default tab spacing (^OT) */

char	insflag = TRUE;			/* INSert toggle */
char	paste_mode = FALSE;		/* Paste mode: auto-indent off */
char	name_typed = FALSE;		/* File name entered by user, unsaved */
char	MRflag	= FALSE;		/* Margin Release toggle */
char	cntlflag = FALSE;		/* Control char. display toggle */
char	repflag = FALSE;		/* Replace flag for ^L */

int scr_ybeg, scr_yend;			/* Horizontal screen limits */
int scr_xbeg, scr_xend;			/* Vertical      "     "    */
int txt_x, txt_y;				/* Text line and col number */

int rt_marg = 0;				/* Right margin (0 = none) */
int lt_marg = LTMARG;				/* Left margin (compile-time fixed) */

/*	Text is stored in the editor as 2 sequential areas with a
 *	GAP between.  It is into this GAP that inserts are made (thereby
 *	decreasing the size of the GAP), conversely deletions enlarge the 
 *	GAP.  The GAP is defined as follows:
 *
 *		gap_beg = memory location of character to the
 *				LEFT of the cursor
 *		gap_end = memory location of character the 
 *				cursor is ON
 *		txt_beg = memory location BEFORE first legitimate
 *				text character
 *		txt_end = memory location of character AFTER last 
 *				legitimate character
 */
char	*gap_beg, *gap_end;		/* Gap definition */
char	*txt_beg, *txt_end;		/* Text definition in memory */

char	*txt_ptr;				/* Temporary text pointer */

char	*blk_beg, *blk_end;		/* Block markers */
char	*tblk_beg, *tblk_end;	/* Block temporary markers */

char	*pmark[10];			/* Place markers: ^K n drops one on */
					/* the next character, ^Q n jumps   */
					/* back; each anchors to its byte   */
					/* and dies when the byte does      */

char	txtname[TXTNAME_SIZE];		/* Edit full file name */

char	response[60];		/* General purpose response buffer */
char	*respptr;			/* ..and pointer	*/
char	respsiz;			/* ..and size		*/

char	s_str[60];			/* Search string buffer */
char	*sptr;				/* ..and pointer	*/
char	s_strsiz;			/* ..and size		*/

char	r_str[60];			/* Replace string buffer */
char	*rptr;				/* ..and pointer	*/
char	r_strsiz;			/* ..and size		*/

char	mod;				/* Signifies modifications made */

int		helplines;			/* Lines of help to display */
int		editlines;			/* Lines in edit window; varies with helplines */

char	*bufptr;			/* Buffer ptr. for malloc */

int	optresult;				/* Usage-error counter: any bad command */
					/* line option makes main() print usage */

int		warnflag = 0;		/* A warning is present */

enum dispmode disp_mode;	/* Global screen refresh flag */

enum helptype helpstate;	/* Global help screen state flag */

enum filemodes filemode;	/* UNIX/MSDOS/MACINTOSH format */
int	autofilemode;			/* ENV or command line options override 
								file mode autodetection */

struct undelnode *undelptr;

/* #######################################################################
 * void edit_exit (int exparm)
 * purpose:
 *     Shut the editor down: leave curses screen mode and exit the
 *     process. Used by the normal quit paths and by the error and
 *     signal handlers.
 * returns:
 *     Does not return.
 * parameters:
 *     int exparm: the process exit status (0 = ok, 1 = error,
 *     3 = terminal too small).
 * notes:
 *     Frees any undo entries left on the stack before exiting.
 * ###################################################################### */
void edit_exit (int exparm)
{
	/* Free any undo entries left (undel() would re-insert the text;
	 * at exit we only release the memory). */
	undo_clear ();
	ts_term_done ();
	printf ("\n");
	exit (exparm);
}
/* #######################################################################
 * static int do_alloc (long allocsize)
 * purpose:
 *     (Re-)allocate the text buffer with room for allocsize bytes of
 *     file plus EXTRAMEM of working space, and lay out its fixed
 *     furniture: from the top of the buffer, the terminating NUL,
 *     TS_LINES-1 padding newlines and the "[EOF]" marker; txt_beg holds
 *     a reserved SENTINEL newline that is never part of the user's
 *     text (save_fname() skips it). The gap initially spans the whole
 *     free area, so the cursor starts on the "[EOF]" marker.
 * returns:
 *     1 on success. 0 if the size does not fit an unsigned (80286
 *     truncation guard) or malloc fails - in both cases the old
 *     buffer stays valid and the editor can continue.
 * parameters:
 *     long allocsize: file size in bytes to make room for (0 for an
 *     empty buffer).
 * notes:
 *     The new buffer is allocated BEFORE the old one is freed, so an
 *     out-of-memory failure never leaves dangling gap pointers.
 *     txt_end ends up pointing at the '[' of "[EOF]" - the marker,
 *     the padding newlines and the NUL all live above txt_end and are
 *     never part of the user's text.
 * ###################################################################### */
static int do_alloc (long allocsize)
{
	long	allocwork;
	unsigned mallarg;
	int	i;
	char *newbuf;

	/* Set up working memory */
	if (allocsize < 0)					/* A negative (corrupt) size */
	{
		return (0);
	}
	allocwork = allocsize + EXTRAMEM;	/* Add buffer space */
	if (allocwork < allocsize)			/* Overflowed the long */
	{
		return (0);
	}

	mallarg = allocwork;			/* Convert to unsigned for malloc() */

	while ((long) mallarg != allocwork)	/* Test for truncation on 80286 */
	{
		allocwork -= 100;
		mallarg = allocwork;
	}
	if ((long) mallarg < (allocsize + 100))	/* Not enough space */
	{
		return (0);
	}

	newbuf = malloc (mallarg);		/* Allocate new buffer first */
	if (newbuf == NULL)				/* Allocation fails; old buffer stays valid */
	{
		return (0);
	}
	free ((char *) bufptr);			/* Release prev. allocation */
	bufptr = newbuf;

	txt_beg = bufptr;
	txt_end = txt_beg + mallarg - 1;	/* Final top memory */

	/* Set last part of memory to newlines + [EOF] label
	   and lastly a NULL so all of text is treated as a string */
	*txt_end-- = 0;
	for (i = 1; i <= TS_LINES - 1; i++, txt_end--)
	{
		*txt_end = '\n';
	}
	*txt_end-- = ']';	/* Special [EOF] marker */
	*txt_end-- = 'F';
	*txt_end-- = 'O';
	*txt_end-- = 'E';
	*txt_end = '[';
	*txt_beg   = '\n';
	gap_beg = txt_beg;
	gap_end = txt_end;
	return (1);			/* Success */
}
/* #######################################################################
 * void edit_init (char *v_name)
 * purpose:
 *     Prepare a fresh editing session: reset the undo list, block
 *     markers and cursor, allocate the empty buffer, and - if a file
 *     name was given - stat the file and load it into a right-sized
 *     buffer. A new file starts TRULY EMPTY: no bytes of user text,
 *     so the [EOF] marker alone sits on the first row and saving an
 *     untouched new file writes 0 bytes. A file ends with a newline
 *     only when RETURN was typed at its end. A loaded file has its
 *     text moved to the start of the working area.
 * parameters:
 *     char *v_name: the file to edit, or NULLCHARPTR for an unnamed
 *     new buffer.
 * notes:
 *     On load failure the file name is dropped and the session
 *     continues as a new file. The "new file" warning means
 *     "nothing was read from disk": it is suppressed for a loaded
 *     0-byte file (the file exists - the buffer honestly mirrors
 *     it). Leaves disp_mode = dpage so the first
 *     display() in main() repaints the whole screen.
 * ###################################################################### */
void edit_init (char *v_name)
{
#ifndef AMIGA
	struct stat filestat;		/* the Amiga uses ts_file_size() */
#endif
	int loaded = 0;			/* The file was opened and read */
	int j;				/* load()'s return */
#if defined(VMS) || defined(AMIGA)
	long allocsize;			/* the platform's size probe */
#endif

	mod = FALSE;
	name_typed = FALSE;		/* A load (or no file) establishes the name */
	undo_clear ();			/* Free buffers and set pointer to NULL */
	blk_beg = blk_end = NULL;
	for (j = 0; j < 10; j++)	/* The place markers die with the  */
	{				/* buffer: every rebuild (a new    */
		pmark[j] = NULL;	/* session, ^K L) clears all ten   */
	}

	/* Initialize the display variables for screen and cursor */
	txt_x = txt_y = 1;
	scr_xbeg = 1; scr_xend = editlines;
	scr_ybeg = 1; scr_yend = TS_COLS;

	if (do_alloc (0L) == 0)				/* Pre-allocate up to EXTRAMEM */
	{
		tpa_err ();						/* No memory; abort */
		edit_exit (1);
	}
	strcpy (txtname, "");
	if (v_name != NULLCHARPTR)			/* Have filespec */
	{
		if (strlen (v_name) >= sizeof (txtname))
		{
			ts_beep ();
			prompt_key ("error: filename too long ");
		}
		else
		{
			strcpy (txtname, v_name);

			/* File present? */
#ifdef AMIGA
			/* The native probe: Lock/Examine/UnLock (the
			 * vclib has no stat). -1 means absent, like
			 * stat()'s -1. */
			allocsize = ts_file_size (txtname);
			if (allocsize >= 0)
#else
			if (stat (txtname, &filestat) != -1)
#endif
			{
				/* Yes. Have enough memory for file? On VMS
				 * the physical size says nothing about the
				 * text-mode stream (the RMS record formats
				 * translate), so the stream is counted
				 * first - its raw length bounds what
				 * load() stores (the translation only
				 * shrinks). */
#ifdef VMS
				allocsize = text_file_len (txtname);
				if (allocsize < 0)
				{
					allocsize = 0;	/* Vanished: load as new */
				}
#endif
#if defined(VMS) || defined(AMIGA)
				if (do_alloc (allocsize))
#else
				if (do_alloc (filestat.st_size))
#endif
				{
					/* Yes, attempt load */
					j = load (txtname);
					if (j == -1)	/* Load fails */
					{
						strcpy (txtname, "");
					}
					else if (j > 0)	/* Read (0 bytes counts) */
					{
						loaded = 1;
					}
				}
				else	/* Not enough memory */
				{
					tpa_err ();
					strcpy (txtname, "");
				}
			}
		}
	}
	status_line ();
	disp_mode = dpage;	/* Display 1st page of text */
	if (gap_beg == txt_beg && !loaded)	/* Nothing read, NEW file */
	{
		display ();				/* Show 1st screen */
		warning ("new file ");	/* Warn user */
		warnflag = 1;			/* Flag; see input routines */
	}
	else					/* Move text to start of working area */
	{
		while (gap_beg > txt_beg)
		{
			*--gap_end = *gap_beg--;
		}
	}
}
/* #######################################################################
 * int main (int argc, char *argv[])
 * purpose:
 *     Program entry point. Initializes the global pointer/size pairs,
 *     parses the command line with the built-in parser, sets up curses
 *     (windows, monochrome attributes, extended keys, signal traps),
 *     calls edit_init() and runs the main edit loop: display() +
 *     key_scan() forever - key_scan dispatches every keystroke to the
 *     command handlers; the loop is only left via edit_exit() from
 *     inside a command.
 * returns:
 *     Never returns normally. exit(1) on a usage error, exit(3) on a
 *     terminal below 80 columns.
 * parameters:
 *     int argc, char *argv[]: as usual. Options may be clustered and
 *     take attached values only: -d/-m/-u file mode, -s78 right
 *     margin (0 = none, the default), -t8 tab width; the first
 *     non-option argument is the file to edit.
 * notes:
 *     The option parser is built in deliberately: the Watcom clib
 *     getopt() hangs on an empty command line under DOS, and ULTRIX's
 *     minimal unistd.h does not declare getopt at all.
 * ###################################################################### */
int main (int argc, char *argv[])
{
	int i;

	respptr = &response[0];		/* Initialize pointers */
	respsiz = sizeof (response) - 1;
	undelptr = NULL;

	sptr = &s_str[0];
	s_strsiz = sizeof (s_str) - 1;

	rptr = &r_str[0];
	r_strsiz = sizeof (r_str) - 1;

	optresult = helplines = 0;	/* Option defaults */
	autofilemode = 1;	/* Default to file mode autodetect */
#ifdef DOS
	filemode = MODE_MSDOS;	/* Default to Dos file type */
#else
	filemode = MODE_UNIX;	/* Default to Unix file type */
#endif


	/* Parse the command line options (built-in parser - no getopt()
	 * dependency: the Watcom clib getopt hangs with an empty command
	 * line on DOS). */
	i = 1;
	while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0')
	{
		char	*arg = argv[i] + 1;

		while (*arg != '\0')
		{
			switch (*arg)
			{
			case 'd':
				autofilemode = 0;
				filemode = MODE_MSDOS;
				break;
			case 'm':
				autofilemode = 0;
				filemode = MODE_MACINTOSH;
				break;
			case 's':
				{
					int value = atoi (arg + 1);

					/* A digit string must follow the 's'
					 * (rejection of -s, -sx); 0 = no margin */
					if (!isdigit (arg[1]) || value < 0)
					{
						optresult++;
					}
					else
					{
						rt_marg = value;
					}
					arg += strlen (arg + 1);
				}
				break;
			case 't':
				{
					int value = atoi (arg + 1);

					if (arg[1] == '\0' || value < 1 || value > 32)
					{
						optresult++;
					}
					else
					{
						tabdef = value;
					}
					arg += strlen (arg + 1);
				}
				break;
			case 'u':
				autofilemode = 0;
				filemode = MODE_UNIX;
				break;
			default:
				optresult++;
			}
			arg++;
		}
		i++;
	}
	if (optresult)
	{
		fprintf (stderr, "\nTextStar, version %s\n\n", tsrev);
		fprintf (stderr, "usage:\n");
		fprintf (stderr, "    %s [-dmu][-sn][-tn] [file]\n\n", argv[0]);
		fprintf (stderr, "options:\n");
		fprintf (stderr, "    -d  MSDOS file mode\n");
		fprintf (stderr, "    -m  Macintosh file mode\n");
		fprintf (stderr, "    -sn set right margin to n (0 = none)\n");
		fprintf (stderr, "    -tn set tab spacing to n\n");
		fprintf (stderr, "    -u  Unix file mode\n\n");
		exit (1);
	}

	/* Bring the terminal up (the I/O backend): curses, the windows,
	 * the modes. TS_COLS/TS_LINES/editlines are set by the backend. */
	ts_term_init ();

	if (TS_COLS < 80)
	{
		ts_term_done ();
		fprintf (stderr, "TextStar: your terminal definition specifies %d columns.\n", TS_COLS);
		fprintf (stderr, "I need at least 80 columns in order to operate properly.\n");
		fprintf (stderr, "Current terminal definition is: %s\n", ts_term_name ());
		fprintf (stderr,	"Press RETURN: ");
		fgetc (stdin);
		exit (3);
	}
	/* rt_marg stays 0 (no margin) unless -sn was given */

	/* Trap signals to our exit routine that preserves user text.
	 * SIGTERM/SIGSEGV/SIGILL are feature-guarded: they exist on
	 * every UNIX and DOS compiler, but DEC C's signal.h on VMS
	 * may carry a smaller set (the same pattern as the KEY_RESIZE
	 * capability check). AMIGA skips the whole block: AmigaOS has
	 * no signal delivery (the vclib's signal.h is a compile-only
	 * stub) - the crash-save handler cannot exist there; the
	 * SIGBREAKF_CTRL-C poll in the main loop is the noted
	 * Amiga-native follow-up. */
#ifndef AMIGA
	signal (SIGINT,  ts_abort);
#ifdef UNIX
	signal (SIGHUP,  ts_abort);
	signal (SIGQUIT, ts_abort);
	signal (SIGSYS,  ts_abort);
	signal (SIGBUS,  ts_abort);
#endif
#ifdef SIGTERM
	signal (SIGTERM, ts_abort);
#endif
#ifdef SIGSEGV
	signal (SIGSEGV, ts_abort);
#endif
#ifdef SIGILL
	signal (SIGILL,  ts_abort);
#endif
#endif /* not AMIGA - no signal delivery on AmigaOS */

	bufptr = NULL;			/* do_alloc() frees the old buffer first */
					/* (free (NULL) is legal - a no-op)     */

	prompt (1, "", NULL, NULL, NULL);	/* Must do this so that newwin()'s auto-clear */
						/* function doesn't clear text on first */
						/* warning() call */

	/* Load file and/or prepare to edit */
	edit_init (argv[i]);	/* argv[i] = the file name (if any) */

	/* Main edit loop - should never exit */
	for ( ;; )
	{
		if (!warnflag)
		{
			display ();		/* Don't erase warnings */
		}

		key_scan ();
	}
}

/* #######################################################################
 * void ts_abort (int sig)
 * purpose:
 *     The signal handler that tries to preserve the user's work when
 *     the editor dies: leave curses, pick a save directory ($HOME on
 *     UNIX, $TEMP/$TMP on DOS, the current directory on VMS), build
 *     an unused "TSsaved.<pid>[.n]" name ("TSsaved.<pid>_<n>" on VMS
 *     - ODS2 names carry one dot), sanity-check the gap pointers,
 *     save the whole text via save_fname() and report what happened.
 *     Fatal signals then re-raise themselves for a core image.
 * returns:
 *     Does not return (exit(1)).
 * parameters:
 *     int sig: the signal number that invoked the handler (SIGINT,
 *     SIGTERM, SIGSEGV, ... per platform).
 * notes:
 *     Re-arms itself with SIG_IGN first so a second signal cannot
 *     interrupt the save. Old SUEsaved.* files are simply not found
 *     any more - the prefix followed the rename.
 * ####################################################################### */
void ts_abort (int sig)
{
	char *homeptr;
	char savname[TXTNAME_SIZE];
	int n;
	FILE *probe;

	ts_term_done ();
	printf ("\n");

	if (signal (sig, SIG_IGN) == SIG_ERR)
	{
		perror ("TextStar signal");
	}

	/* Look for a directory to save the work in */
#ifdef UNIX
	if ((homeptr = getenv ("HOME")) == (char *) NULL ||
		strlen (homeptr) > TXTNAME_SIZE - 32)
	{
		homeptr = "/tmp";	/* not good, better than nothing */
	}
#endif
#ifdef DOS
	homeptr = getenv ("TEMP");
	if (homeptr == (char *) NULL)
	{
		homeptr = getenv ("TMP");
	}
	if (homeptr == (char *) NULL || strlen (homeptr) > TXTNAME_SIZE - 32)
	{
		homeptr = ".";		/* current directory */
	}
#endif
#ifdef VMS
	homeptr = "";		/* The current directory: VMS file
				 * names carry no separator before
				 * the file itself. */
#endif
#ifdef AMIGA
	homeptr = "T:";		/* The Amiga temp assign: the colon is
				 * the separator, no slash follows. */
#endif

	/* Build a unique filename that is not in use (replaces tempnam()) */
	for (n = 0; n < 1000; n++)
	{
		if (n == 0)
		{
#ifdef AMIGA
			/* No getpid() on AmigaOS: the probe loop's own
			 * counter provides the uniqueness. */
			sprintf (savname, "%sTSsaved.%d", homeptr, 1);
#else
#ifdef VMS
			sprintf (savname, "%sTSsaved.%ld", homeptr,
				(long) getpid ());
#else
			sprintf (savname, "%s/TSsaved.%ld", homeptr, (long) getpid ());
#endif
#endif
		}
		else
		{
#ifdef AMIGA
			sprintf (savname, "%sTSsaved.%d", homeptr, n + 1);
#else
#ifdef VMS
			sprintf (savname, "%sTSsaved.%ld_%d", homeptr,
				(long) getpid (), n);
#else
			sprintf (savname, "%s/TSsaved.%ld.%d", homeptr,
				(long) getpid (), n);
#endif
#endif
		}
		if ((probe = fopen (savname, "rb")) == (FILE *) NULL)
		{
			break;		/* Name not taken */
		}
		fclose (probe);
	}

	strcpy (txtname, savname);	/* Make it the new filename */

	fprintf (stderr, "TextStar: ");	/* Display signal received */
	switch (sig)
	{
#ifdef UNIX
	case SIGHUP:
		fprintf (stderr, "Hangup");
		break;
	case SIGQUIT:
		fprintf (stderr, "Quit");
		break;
	case SIGSYS:
		fprintf (stderr, "Bad system call");
		break;
	case SIGBUS:
		fprintf (stderr, "Bus error");
		break;
#endif
	case SIGINT:
		fprintf (stderr, "Interrupt");
		break;
#ifdef SIGTERM
	case SIGTERM:
		fprintf (stderr, "Terminate");
		break;
#endif
#ifdef SIGSEGV
	case SIGSEGV:
		fprintf (stderr, "Segment violation");
		break;
#endif
#ifdef SIGILL
	case SIGILL:
		fprintf (stderr, "Illegal instruction");
		break;
#endif
	}
	fprintf (stderr, " signal received, attempting to save your work...");

	/* Do a little sanity checking before attempting save */
	if ((gap_beg > txt_end) || (gap_beg < txt_beg) ||
		(gap_end > txt_end) || (gap_end < txt_beg))
	{
		gap_beg = gap_end = (txt_beg + (txt_end - txt_beg) / 2);
	}

	if (save_fname ())
	{
		fprintf (stderr, "\nTextStar: work saved to \"%s\".\n", txtname);
	}
	/* Note: 'vi' uses /usr/preserve/[username] directory & sends mail */

#ifdef UNIX
	if (sig == SIGSYS || sig == SIGILL || sig == SIGBUS ||
		sig == SIGSEGV)
	{
		kill (0, sig);	/* try for core image too */
	}
#endif
	exit (1);
}

/********************** FILE I/O ROUTINES *********************/

