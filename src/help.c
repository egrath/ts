/* #######################################################################
 * help.c - TextStar: the overlay screens.
 * purpose:
 *     The help screens and the info screen: the four help tables
 *     (generated from docs/help star files by docs/help/regen.sh), the
 *     row painter, do_help and the per-menu help showers, the
 *     persistent-help-window toggle and the ^K I info screen.
 * notes:
 *     All of these paint into a curses window (the edit window as a
 *     timed overlay, or the persistent help window) and wait for
 *     one key. See display.c for the widgets they use.
 * ####################################################################### */

#include "ts.h"
#include "version.h"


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
#define CP7 "  `^A` word left                           `^U` unerase          `^V` replay macro"
#define CP8 "  `^F` word right                                              `^^` change case"
#define CP9 ""
#define CP10 "     For further help, press K for block/file, Q for quick, O for onscreen."
#define CP11 ""
#define CQ0 "                                QUICK MENU HELP"
#define CQ1 "                                "
#define CQ2 "     CURSOR             SEARCHING           MODE                ERASE"
#define CQ3 " `^QS` start of line  `^QF` find            `^QP` paste/indent    `^QY` line"
#define CQ4 " `^QD` end of line    `^QA` replace         `^QV` ins./overwr."
#define CQ5 " `^QR` beg. of doc"
#define CQ6 " `^QC` end of doc         MACRO"
#define CQ7 " `^QI` line number    `^QM` record"
#define CQ8 "                    `^QE` replay"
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
 * void block_hlp (void)
 * purpose:
 *     Show the ^K block/file command help: in the persistent help
 *     window when help mode is on, otherwise as a timed overlay in
 *     the edit window ("press any key").
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void block_hlp (void)
{
	enum	helptype	htype;

	htype = BLOCK;

	if (helplines)
	{
		do_help (htype, helpwin);		/* Show it in separate window */
	}
	else
	{
		do_help (htype, editwin);		/* Show in edit window */
		wattrset (editwin, PROMPTATTR);
		wmove (editwin, HELP_PROMPT_ROW, 0);
		wp1 ("Press any key");
		wattrset (editwin, A_NORMAL);
		wrefresh (editwin);
		wait_key ();
	}
}
/* #######################################################################
 * void quick_hlp (void)
 * purpose:
 *     Show the ^Q quick-command help (persistent window or timed
 *     overlay, like block_hlp).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void quick_hlp (void)
{
	if (helplines)
	{
		do_help (QUICK, helpwin);
	}
	else
	{
		do_help (QUICK, editwin);		/* Show in edit window */
		wattrset (editwin, PROMPTATTR);
		wmove (editwin, HELP_PROMPT_ROW, 0);
		wp1 ("Press any key");
		wattrset (editwin, A_NORMAL);
		wrefresh (editwin);
		wait_key ();
	}
}
/* #######################################################################
 * void onscr_hlp (void)
 * purpose:
 *     Show the ^O onscreen-command help (persistent window or timed
 *     overlay, like block_hlp).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void onscr_hlp (void)
{
	if (helplines)
	{
		do_help (ONSCREEN, helpwin);
	}
	else
	{
		do_help (ONSCREEN, editwin);		/* Show in edit window */
		wattrset (editwin, PROMPTATTR);
		wmove (editwin, HELP_PROMPT_ROW, 0);
		wp1 ("Press any key");
		wattrset (editwin, A_NORMAL);
		wrefresh (editwin);
		wait_key ();
	}
}

/* #######################################################################
 * void info_func (void)
 * purpose:
 *     The ^K I info screen: version/copyright, edited file with cursor
 *     position, modified flag, file mode, margins, tab width, control-
 *     character display, memory usage (text bytes vs free gap), and
 *     terminal type. Waits for any key and repaints.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void info_func (void)
{
	char	modestr[20];

	switch (filemode)
	{
	case MODE_UNIX:
		strcpy (modestr, "Unix");
		break;
	case MODE_MSDOS:
		strcpy (modestr, "MSDOS");
		break;
	case MODE_MACINTOSH:
		strcpy (modestr, "Macintosh");
		break;
	default :
		strcpy (modestr, "??????");
		break;
	}
	status (0, "TextStar, version %s", tsrev, NULL);
	werase (editwin);		/* The info screen hides ALL text */
	wmove (editwin, 0, 0);
	wp4 ("           Editing: `%s` at line `%u` column `%u`\n", txtname, txt_x, txt_y);		/* show full name */
	wp2 ("          Modified: `%s`\n", mod ? "Yes" : "No");
	wp2 ("         File mode: `%s`\n", modestr);
	wp2 ("      Right margin: `%d`\n", rt_marg);
	wp2 ("    Hard tab width: `%d`\n", tabdef);
	wp2 ("Control characters: `%s`\n", cntlflag ? "On" : "Off");
	wp3 ("      Memory usage: `%u` bytes `%u` free\n",
	     gap_beg - txt_beg + txt_end - gap_end, gap_end - gap_beg - 1);
	wp2 ("       Macro steps: `%d`\n", macro_steps ());
	wp2 ("     Terminal type: `%s`\n", longname ());
	wattrset (editwin, PROMPTATTR);
	wmove (editwin, HELP_PROMPT_ROW, 0);
	wp1 ("Press any key");
	wattrset (editwin, A_NORMAL);
	wrefresh (editwin);
	wait_key ();					/* Get key */
	status_line ();
	disp_mode = dpage;			/* Repaint text */
}

/* #######################################################################
 * void toggle_help (void)
 * purpose:
 *     Toggle the 8-line persistent help window at the top of the
 *     screen: destroy and recreate the curses windows (they overlap
 *     differently), re-apply keypad/attributes and repaint.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     editlines (the edit window height) follows helplines. The
 *     prompt(1, "") dance is needed so newwin()'s auto-clear does not
 *     wipe text on the first warning().
 * ####################################################################### */
void toggle_help (void)
{
	if (helplines)
	{
		helplines = 0;
		delwin (helpwin);
	}
	else
	{
		helplines = 8;
	}
	delwin (editwin);			/* Kill current curses windows */
	delwin (promptwin);
	editlines = LINES - helplines - 2;	/* Status line + ruler on top */
	scr_xend = editlines;
	/* Set up new windows: */
	editwin   = newwin (editlines, COLS, helplines + 2, 0);	/* Next 2 overlap */
	promptwin = newwin (1, COLS, helplines + 2, 0);
	wattrset (promptwin, A_BOLD);
	keypad (editwin, TRUE);		/* Interpret extended keycodes */
	keypad (promptwin, TRUE);
	prompt (1, "", NULL, NULL, NULL);			/* Avoid autoclear */
	status_line ();				/* Clear expert help message */
	disp_mode = dpage;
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
