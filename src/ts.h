/* #######################################################################
 * ts.h - TextStar, global definitions and declarations.
 * purpose:
 *     The one shared header of the editor: system includes, the curses
 *     setup (with prototype gap-fills for ULTRIX cursesX.h), the
 *     monochrome video attributes, all global variables, the shared
 *     enums and structs, and the prototypes of every function.
 * notes:
 *     TextStar keeps the entire text in one malloc'd GAP BUFFER:
 *
 *         txt_beg          gap_beg    gap_end        txt_end
 *           v                 v          v              v
 *           [text before cursor][.. free ..][text after cursor][EOF]...
 *
 *     The cursor lives in the gap. Inserting shrinks the gap, deleting
 *     grows it, and text_move() relocates it to the cursor position -
 *     so a cursor position is simply the gap position. txt_end points
 *     at the "[EOF]" marker (followed by padding newlines and a NUL)
 *     that terminates the text so it can be treated as a string.
 *     Block markers (blk_beg/blk_end) must jump the gap whenever the
 *     gap moves past them.
 * ####################################################################### */

/* ================== GLOBAL INCLUDES ================= */

/* NOTE: curses.h is NOT included here on purpose: curses is only one
 * I/O backend (src/io_curses.c), and the core must not know it
 * exists. The core talks to the terminal through the ts_ functions
 * below; a different backend (io_vms.c, io_panos.c, ...) implements
 * the same surface without curses. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <signal.h>
#ifdef AMIGA
/* The native file/existence surface: the vclib carries no unistd.h
 * or sys/ headers - Lock/Examine/UnLock replace stat(), Delay()
 * replaces sleep() (DOSBase lives in io_amiga.c). */
#include <dos/dos.h>
#include <inline/dos_protos.h>
extern struct DosLibrary *DOSBase;	/* the vbcc startup defines it */
#else
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#endif

#include <signal.h>

/* ===================== GLOBAL DEFINES =================== */

#ifndef TRUE
#define TRUE	1
#define	FALSE	0
#endif

/* ====================== I/O BACKEND ===================== */
/*
 * The terminal-independent vocabulary of the I/O layer. Everything
 * here is implemented by the ONE backend file that is linked in
 * (src/io_curses.c today); the core never includes curses.h.
 */

/* Video attributes: bit flags, combinable with | */
#define	TS_ATTR_NORMAL	0x00
#define	TS_ATTR_BOLD	0x01
#define	TS_ATTR_UL	0x02		/* underline */
#define	TS_ATTR_REV	0x04		/* reverse video */

/* The semantic attributes (what each screen element wears) */
#define	STATUS_VIDEO	TS_ATTR_UL	/* Status line	*/
#define	CONTROL_VIDEO	TS_ATTR_UL	/* Control characters */
#define	FLAG_VIDEO	TS_ATTR_NORMAL	/* "<" flags	*/
#define	PROMPT_VIDEO	TS_ATTR_BOLD	/* Prompts	*/
#define	BLOCK_VIDEO	TS_ATTR_BOLD	/* Block text	*/
#define	EOF_VIDEO	TS_ATTR_BOLD	/* [EOF] marker	*/

/* The windows: a fixed set, opaque handles in the backend */
enum ts_win
{
	TS_WIN_STATUS,		/* Top line */
	TS_WIN_RULER,		/* Tab ruler below it */
	TS_WIN_EDIT,		/* The text */
	TS_WIN_PROMPT,		/* Overlaps the edit window's first row */
	TS_WIN_HELP,		/* The persistent help window (when on) */
	TS_WIN_COUNT
};

/* Extended key codes: the backend translates whatever the terminal
 * delivers into these; 0x00-0xFF are literal characters. */
#define	TS_KEY_DOWN		0x101
#define	TS_KEY_UP		0x102
#define	TS_KEY_LEFT		0x103
#define	TS_KEY_RIGHT	0x104
#define	TS_KEY_HOME		0x105
#define	TS_KEY_END		0x106
#define	TS_KEY_NPAGE	0x107
#define	TS_KEY_PPAGE	0x108
#define	TS_KEY_IC		0x109		/* insert char */
#define	TS_KEY_EIC		0x10a		/* exit insert (shift-IC) */
#define	TS_KEY_DC		0x10b		/* delete char */
#define	TS_KEY_DL		0x10c		/* delete line */
#define	TS_KEY_BACKSPACE	0x10d
#define	TS_KEY_ENTER	0x10e
#define	TS_KEY_SLEFT	0x10f		/* shift-left */
#define	TS_KEY_SRIGHT	0x110		/* shift-right */
#define	TS_KEY_SR		0x111		/* scroll up one line */
#define	TS_KEY_SF		0x112		/* scroll down one line */
#define	TS_KEY_SFIND	0x113
#define	TS_KEY_HELP		0x114
#define	TS_KEY_SUSPEND	0x115
#define	TS_KEY_RESIZE	0x116		/* the terminal was resized */

#ifndef max
#define max(a,b) (((a)>(b))?(a):(b))
#endif

#define NULLCHARPTR (char *) 0

#define	TABDEF	5			/* default TAB width (WordStar) */

#define	LTMARG	1			/* left margin column (fixed at
					compile time for now) */

/* ASCII control characters: */
#define CNTRL_AT 0x00
#define	CNTRL_A	0x01
#define	CNTRL_B	0x02
#define	CNTRL_C	0x03
#define	CNTRL_D	0x04
#define	CNTRL_E	0x05
#define	CNTRL_F	0x06
#define	CNTRL_G	0x07
#define	CNTRL_H	0x08
#define	CNTRL_I	0x09
#define	CNTRL_J	0x0A
#define	CNTRL_K	0x0B
#define	CNTRL_L	0x0C
#define	CNTRL_M	0x0D
#define	CNTRL_N	0x0E
#define	CNTRL_O	0x0F
#define	CNTRL_P	0x10
#define	CNTRL_Q	0x11
#define	CNTRL_R	0x12
#define	CNTRL_S	0x13
#define	CNTRL_T	0x14
#define	CNTRL_U	0x15
#define	CNTRL_V	0x16
#define	CNTRL_W	0x17
#define	CNTRL_X	0x18
#define	CNTRL_Y	0x19
#define	CNTRL_Z	0x1A

#define BS	0x08
#define	CR	0x0D
#define	DEL	0x7F
#define	ESC	0x1B
#define	LF	0x0A

#define	CASE_INVERT	0x1E		/* Control-^ command key */

#ifndef PATH_MAX
#define PATH_MAX 260
#endif

/* ================= GLOBAL VARIABLES ================= */

extern	int	tabdef;			/* Default tab width */
extern	int	scr_length;		/* Screen height */
extern	int	scr_width ;		/*   "    width */

						/* Screen coordinates */
extern	int scr_ybeg;	/* first column */
extern	int scr_yend;	/* last column */
extern	int scr_xbeg;	/* first text row */
extern	int scr_xend;	/* last text row */

extern	int txt_x;		/* Current cursor row */
extern	int txt_y;		/*   "       "    column */

extern	int rt_marg;	/* Right margin (0 = none) */
extern	int lt_marg;	/* Left margin column (compile-time fixed) */

extern	char	*gap_beg, *gap_end;	/* The gap: text before the cursor ends
					 * at gap_beg, text after the cursor
					 * starts at gap_end */
extern	char	*txt_beg, *txt_end;	/* Buffer limits; txt_end points at the
					 * "[EOF]" marker */

extern	char	*txt_ptr;		/* General purpose pointer */

extern	char	*blk_beg, 		/* Marked block: begins at blk_beg, */
				*blk_end,	/* ends before blk_end. tblk_* are  */
				*tblk_beg,	/* the temporaries while the block  */
				*tblk_end;	/* is being moved/resized           */

extern	char	*pmark[10];		/* Place markers: ^K 0-9 drops one  */
					/* onto the next character, ^Q 0-9  */
					/* jumps back to it; each anchors   */
					/* to its byte and dies with it     */

#define TXTNAME_SIZE (PATH_MAX + FILENAME_MAX + 1)
extern	char	txtname[TXTNAME_SIZE];		/* Current filename */

extern	char	s_str[];		/* External array for ^L */
extern	char	*sptr;			/* pointer to same */
extern	char	s_strsiz;		/* size of same */

extern	char	r_str[];		/* Replace (^QA) string buffer */
extern	char	*rptr;			/* ..and pointer	*/
extern	char	r_strsiz;		/* ..and size		*/
extern	int		repkey;			/* ..and ("*") key flag */
extern	char	repflag;		/* ..and find or replace flag */

extern	char	mod;			/* File modified flag */

extern	char	response[];		/* Response buffer */
extern	char	*respptr;		/* pointer to same */
extern	char	respsiz;		/* size of same */

extern	char	*bufptr;		/* General purpose pointer */

extern	char	insflag;		/* INSert mode flag */
extern	char	paste_mode;		/* Paste mode: auto-indent off */
extern	char	name_typed;		/* File name entered by user, unsaved */
extern	char	MRflag;			/* Margin Release flag */
extern	char	cntlflag;		/* Control char. display on/off */

extern	int		warnflag;		/* A warning is present */
extern	int		helplines;		/* Lines of help to display */
extern	int		editlines;		/* Varies with helplines */

enum mvmode	/* Global flags for move_y() */
{
	moveword, movechar
};
enum mvdir
{
	moveback, movefwd
};

/*
 * Global flags for display(). *NOTE - these values are ORDINAL*:
 */
enum dispmode
{
	dnothing,	/* No redisplay 								*/
	dtoeol,		/* Redisplay to end of line 					*/
	dtoeolhc,	/*     "      "  "  "   "    with Hard CR flag	*/
	dtoeos,		/* Delete line or redisplay to end of screen	*/
	dinsln,		/* Insert line or redisplay from line above		*/
	dpage,		/* Redisplay entire screen						*/
	dpages,		/*     "        "      "   with 1/2 page scroll */
	dscrlup,	/* Scroll screen up								*/
	dscrldn		/*    "      "   down							*/
};
extern enum dispmode disp_mode;		/* Global screen refresh flag */

enum helptype
{
	REFRESH,	/* Flag refresh					*/
	PRIMARY,	/* Initial menu					*/
	QUICK,		/* Quick commands menu			*/
	BLOCK,		/* Block     "      "			*/
	ONSCREEN	/* Onscreen  "      "			*/
};

extern	enum	helptype	helpstate;

enum directions
{
	BACKWARD, FORWARD
};

enum filemodes
{
	MODE_UNIX, MODE_MSDOS, MODE_MACINTOSH
};
extern	int	autofilemode;

extern	enum	filemodes	filemode;

struct undelnode
{
	char *text;
	unsigned size;
	enum directions direction;
	struct undelnode *next, *previous;
};

extern	struct	undelnode	*undelptr;

/* ================== GLOBAL FUNCTION PROTOTYPES ================ */

/* data.c - gap-buffer primitives: cursor positioning, the gap itself,
 * undo-save. See the full documentation at each definition. */
extern char * start_line (char *line);
extern char * next_line (char *line);
extern int new_line (int ntime);
extern int column (char *line);
extern int text_move (void);
extern int line_y (int col);
extern int move_x (int line_no);
extern int move_y (enum mvdir direction, enum mvmode mode);
extern void move_ptr (void);
extern char * strtoup (char *str);
extern char invert (char c);
extern void undo_clear (void);
extern int undel (void);
extern int undel_save (char *txt_start, unsigned txt_size,
	enum directions undel_direction);
extern int text_ins (char *ins_beg, char *ins_end,
	enum directions direction);

/* display.c - all curses output: status/prompt windows, screen
 * repainting, the message helpers, the ULTRIX shims. */
extern char abandon (void);
extern int wait_key (void);
extern void out_char (char a);
extern void stat_print (int col, char *st1, char *st2, char *st3);
extern void status (int col, char *st1, char *st2, char *st3);
extern void status_line (void);
extern void display_invalidate (void);		/* force the tracked painters once */
extern void resize_apply (void);		/* apply a terminal resize */
extern int prompt (int col, char *st1, ...);
extern void warning (char *strptr);
extern int prompt_st (char *st1, char *st2, char *inputst, int inlen);
extern int prompt_key (char *strptr);
extern void display (void);
extern void xw_printw (int w, char *string1, ...);
extern void val_err (void), not_found (void), key_err (void), tpa_err (void);

/* help.c - the overlay screens: the help tables, do_help, the
 * per-menu help showers, the persistent-help toggle, the info
 * screen. */
extern int blk_err (char level);
extern void do_help (enum helptype helprequest, int w);
extern void block_hlp (void), quick_hlp (void), onscr_hlp (void);
extern void info_func (void);
extern void toggle_help (void);

/* macro.c - macro recording and replay; ts_getkey is the one input
 * funnel every key read goes through. */
extern int ts_getkey (int w);
extern int macro_entry (void);
extern int macro_replaying (void);
extern int macro_esc_peek (void);
extern void macro_rec (int key);
extern void macro_start (int reps, int until);
extern void macro_record (void);
extern void macro_replay (void);
extern int macro_steps (void);
extern int macro_state (void);
extern void macro_error (void);

/* edit.c - the text-editing commands: entry, deletion, reformatting,
 * settings and navigation. */
extern int del_right (void);
extern void goto_line (void), tab_set (void), rm_set (void);
extern void reform (void);
extern void mar_rel (void);
extern void case_invert (void);
extern void del_word (void), del_line (void), insert_newline (void);
extern int split_line (int keep_cursor);
extern void repaint (void), add_text (int ch), del_left (void);

/* search.c - find and replace. */
extern int find_func (void);
extern void repl_func (void);
extern int find (void);
extern int replace (void);
extern void rep_find (void);

/* blocks.c - the marked-block operations and their file commands. */
extern void writeblk (void), readblk (void);
extern void block_funcs (int funcno);

/* files.c - files, sessions and the shell escape. */
extern int name (void);
extern int save_fname (void);
extern void quit_func (void), save_func (void), exit_func (void);
extern void new_file (void);
extern int save (char *s_name, char *s_type);
extern int load (char *l_name);
extern long text_file_len (char *l_name);	/* VMS: the text-mode
						 * stream length */
#ifdef AMIGA
extern long ts_file_size (const char *name);	/* Lock/Examine/UnLock:
						 * -1 when absent */
#endif
extern void set_file_mode (void);
extern void do_shell (void);

/* ts.c - program startup, buffer allocation, exit path. */
extern void edit_init (char *v_name);
extern void edit_exit (int exparm);
extern void ts_abort (int sig);

/* command.c - key dispatch: the main loop and the ^Q/^K/^O menus. */
extern void key_scan (void);
extern void q_key (void), k_key (void), o_key (void);

/* Terminal size: the backend keeps these current (init + resize). */
extern	int	TS_COLS, TS_LINES;

/* ============== I/O BACKEND PROTOTYPES (io_curses.c) =============== */

extern void ts_term_init (void);		/* curses in, windows, modes */
extern void ts_term_layout (void);		/* window geometry (help mode) */
extern void ts_term_resize (void);		/* terminal resize: re-read + rebuild */
extern void ts_term_done (void);		/* endwin */
extern void ts_term_recover (void);		/* re-enter after a shell-out */
extern void ts_set_cursor (int w, int row, int col);
extern void ts_attr_set (int w, unsigned attr);	/* the window's attr state */
extern void ts_attr_on (int w, unsigned attr);
extern void ts_attr_off (int w, unsigned attr);
extern void ts_addch (int w, int ch);		/* wears the state */
extern void ts_addstr (int w, char *s);		/* wears the state */
extern void ts_put_cell (int w, int ch, unsigned attr);	/* explicit, ignores the state */
extern void ts_copy_bg (void);			/* the prompt underlay quirk */
extern void ts_touch (int w);			/* mark the window changed */
extern void ts_clrtoeol (int w);
extern void ts_erase (int w);
extern void ts_rule (int w, unsigned attr);	/* a full-width line */
extern void ts_update (int w);			/* wnoutrefresh */
extern void ts_flush (void);			/* doupdate */
extern void ts_refresh (int w);			/* wrefresh */
extern void ts_scroll_ok (int w, int on);	/* hardware-scroll permission */
extern void ts_delete_line (int w);		/* the DOS hardware line ops */
extern void ts_insert_line (int w);
extern int ts_read_key (int w);			/* blocking, translated */
extern int ts_peek_key (void);			/* non-blocking, -1 = none */
extern void ts_unread_key (int k);		/* push back (LIFO) */
extern void ts_beep (void);
extern char * ts_term_name (void);	/* the terminal's verbose name */
extern void ts_cursor_visible (int on);

/* ===================== GLOBAL MACROS ==================== */

#define wp1(str1) ts_clrtoeol (TS_WIN_EDIT); xw_printw (TS_WIN_EDIT, str1)

/* The "press any key" row on the overlay help and info screens:
 * 0-based in the edit window - with the 80x12 help block on
 * screen rows 3..14 this is the 16th screen row on a standard
 * terminal: content, one blank row, the prompt - the same row
 * for the help tables and the ^K-I info screen. */
#define HELP_PROMPT_ROW 13
#define wp2(str1, str2) ts_clrtoeol (TS_WIN_EDIT); xw_printw (TS_WIN_EDIT, str1, str2)
#define wp3(str1, str2, str3) ts_clrtoeol (TS_WIN_EDIT); \
	xw_printw (TS_WIN_EDIT, str1, str2, str3)
#define wp4(str1, str2, str3, str4) ts_clrtoeol (TS_WIN_EDIT); \
	xw_printw (TS_WIN_EDIT, str1, str2, str3, str4)
