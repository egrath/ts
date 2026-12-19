/* #######################################################################
 * io_amiga.c - TextStar I/O backend: AmigaOS 2.0+ (V36) Intuition.
 * purpose:
 *     The Amiga sibling of io_curses.c / io_vms.c: the whole ts_
 *     surface from ts.h, rendered on ONE custom Intuition screen.
 *     The five ts_win windows are cell regions of one borderless
 *     window's RastPort (the curses model - the prompt overlaps
 *     the edit display's first row; the touched-window REVEAL
 *     restores the edit row when a prompt ends, from the
 *     per-window CELL SHADOW the paints record); attributes ride
 *     the V36
 *     SOFT STYLES (SetSoftStyle: FSF_BOLD = the classic overprint,
 *     FSF_UNDERLINED = under the baseline; reverse = a pen swap);
 *     input is the documented IDCMP_RAWKEY + MapRawKey() pair, the
 *     fixed raw codes above 0x40 map straight to TS_KEY_*.
 * notes:
 *     Every call used is V36 or older (the autodoc survey):
 *     OpenScreen/NewScreen (1.x), OpenWindow/NewWindow, OpenFont/
 *     SetFont, Move/Text/RectFill/ClearEOL, SetAPen/SetBPen/
 *     SetDrMd, SetSoftStyle/AskSoftStyle, DisplayBeep, WaitPort/
 *     GetMsg/ReplyMsg, MapRawKey (keymap.library V36).
 *     The unused parameters of the no-op hooks stay unnamed-cast
 *     free: vbcc (the only compiler of this file) does not warn
 *     about them, and the (void)-cast statements themselves trip
 *     its warning 153.
 *     The library bases are the NDK's global-base convention; the
 *     protos reference them as externs, amiga.lib resolves through
 *     them. DOSBase is NON-static on purpose: the CORE's
 *     Delay()-for-sleep() calls (ts.h's AMIGA include branch)
 *     need the same base.
 *     The stack: the editor's locals (the 2K I/O buffers) want a
 *     stack well over the 2.0 Shell default - launch with the
 *     "stack" command or from a script that sets it (16K is
 *     comfortable).
 *     THE BUILD (cross, on the UNIX host - vbcc + the NDK):
 *         make -f Makefile.amiga
 *     THE VERIFY CHECKLIST (the probe first: tests/amigaprobe.c):
 *     - Ctrl+letter maps through MapRawKey to 0x01-0x1A (the
 *       WordStar control set) - the probe's key sweep prints
 *       every raw code + mapping
 *     - the soft styles render on the target's topaz (bold =
 *       the overprint, underline under the baseline)
 *     - the pen-swap reverse reads on the monochrome screen
 *     - the complement-cell cursor visibility
 *     - PAL (640x256 = 80x32) vs NTSC (640x200 = 80x25) geometry
 *     - DisplayBeep as the bell
 *     - the do_shell round trip (system() via the vclib, the
 *       screen re-open through ts_term_recover)
 *     - the stack size under a big file
 * ####################################################################### */

#include "ts.h"

#ifdef AMIGA

#include <exec/types.h>
#include <exec/ports.h>
#include <exec/lists.h>			/* IsListEmpty: the coalescing
					 * check (a pending IDCMP
					 * message = a key) */
#include <exec/memory.h>			/* AllocMem/FreeRaster's pool */
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <devices/inputevent.h>
#include <devices/keymap.h>
#include <exec/avl.h>			/* NDK 3.9 gap: the inline exec
					 * header's AVL section needs it */
#include <inline/exec_protos.h>
#include <inline/dos_protos.h>
#include <intuition/classusr.h>		/* NDK 3.9 gap: Msg for the inline
					 * intuition header's gadget-method part */
#include <inline/intuition_protos.h>
#include <inline/graphics_protos.h>
#include <inline/keymap_protos.h>
#include "version.h"				/* tsrev: the About text */

/* The library bases (the NDK's global-base convention - see the
 * file header): the proto headers declare them as externs with
 * these exact types; these are the DEFINITIONS - EXCEPT DOSBase:
 * the vbcc startup.o already defines (and opens) it for the C
 * library, so this file only USES it - never opens, never closes. */
struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *KeymapBase;
extern struct ExecBase *SysBase;	/* the vbcc startup defines it */

static struct Screen *the_screen;
static struct Window *the_window;
static struct RastPort *rp;			/* the_window->RPort: the
						 * BLIT TARGET ONLY */
static struct BitMap *obm;			/* the offscreen backing
						 * plane - all drawing
						 * lands here (the
						 * virtual-screen model:
						 * the intermediate states
						 * never reach the display;
						 * one blit per flush) */
static struct RastPort orp;			/* the drawing rastport
						 * over obm - layer-less:
						 * the per-call layer
						 * locking of the window
						 * rastport is the slow
						 * path on a 7MHz 68000 */
static int obm_w;				/* the allocated sizes */
static int obm_h;				/* (FreeRaster's demand) */
static struct TextFont *the_font;		/* topaz 8, a ROM font */
static struct TextAttr topaz = { "topaz.font", 8, FS_NORMAL, FPF_ROMFONT };

/* The five windows as cell regions of the one window. rorg[] is a
 * window's first row; the tracked cursor (wrow/wcol) and the attr
 * state are per-window exactly as in the other backends. */
static int rorg[TS_WIN_COUNT];
static int wrow[TS_WIN_COUNT];
static int wcol[TS_WIN_COUNT];
static unsigned wattr[TS_WIN_COUNT];
static unsigned long softmask;		/* the style bits this font allows */
static int curvis = 1;			/* the cursor visibility flag */
static int term_ok = 0;			/* the init succeeded */
/* The cursor's owner window - the core's last ts_set_cursor (the
 * curses "which window's cursor refreshes place" discipline: the
 * display cycle ends with the edit window, a prompt with the
 * prompt). The POSITION is the window's tracked cursor - the
 * same state the paints advance (curses' one-per-window cursor);
 * the prompt's echo moves it, display() sets it explicitly. */
static int cwin = TS_WIN_EDIT;
/* The drawn bookkeeping makes the undraw exact: a cursor block
 * that a paint covered must never be complemented back (that
 * would invert a normal cell). */
static int drawn = 0;			/* a cursor block is up */
static int dwin;			/* where it was drawn */
static int drow;
static int dcol;
static int painted_over = 0;		/* a paint covered it */
/* THE CONTEXT CLASSIFIER (the menu injection's escape rule): where
 * the core's read is parked, classified by the last refresh signal
 * - display()'s tail is ts_cursor_visible(1) = MAIN; the prompt
 * echo's refresh is PROMPT; the "Press any key" helps' refreshes
 * are the only EDIT refreshes outside display() = HELP. The menu
 * injection escapes the non-main contexts with a ^U (which aborts
 * prompt_st, dismisses prompt_key and the helps) - and NEVER from
 * MAIN, where ^U is the Unerase command (a phantom undo on every
 * pick would be a silent data change). */
#define CTX_MAIN	0
#define CTX_PROMPT	1
#define CTX_HELP	2
static int the_context = CTX_MAIN;
/* The per-window CELL SHADOW: what each window last painted on
 * its region (chars + attrs). ts_touch(w) marks a window dirty;
 * the reveal at the next ts_update of another window (VMS's
 * rule) repaints the region from the shadow - the backend's
 * equivalent of curses' touched-window re-blit: the core's
 * prompt() touches the edit window so the edit text re-covers
 * the prompt row when the prompt ends. */
static int	blit_y1 = 0x7FFFFFFF;
static int	blit_y2 = -1;			/* empty until a draw */
static char	*shadow_c[TS_WIN_COUNT];	/* the chars (' ') */
static unsigned *shadow_a[TS_WIN_COUNT];	/* the attrs (NORMAL) */
static int	dirty[TS_WIN_COUNT];		/* ts_touch armed it */
static int	wrows[TS_WIN_COUNT];		/* the region's rows */
/* THE RUN COLLECTOR: the core paints CELL BY CELL (the curses
 * design - ts_addch per character); a full-page repaint is ~1700
 * single-character Text() calls, each paying the graphics-library
 * call overhead - the 200-300ms scroll. The collector batches
 * consecutive same-attribute cells at contiguous columns into a
 * pending run and issues ONE Text() per run at the flush points -
 * a C-file line becomes 1-2 runs instead of 40-80 calls (~30x
 * fewer graphics calls per scroll). The shadow record and the
 * cursor-covering report happen at APPEND time (the semantics of
 * the reveal and the ghost-block guard are unchanged); the
 * graphics draw happens at the flush. */
static char	pend_buf[160];			/* the run's bytes */
static unsigned	pend_attr;			/* its attribute */
static int	pend_n;				/* the byte count */
static int	pend_w;				/* the window */
static int	pend_row;			/* the start cell */
static int	pend_col;
static int	pend_live = 0;			/* a run is pending */

/* The input surface: the backend's own KEY FIFO. The pump drains
 * the IDCMP port wholesale - key-ups are replied and DISCARDED
 * (they carry no key; letting them sit made the blit's coalescing
 * check see phantom input: the load's ENTER key-up arriving mid-
 * paint skipped the page's blit, "blank until a key"), key-downs
 * are translated and queued. The reads serve the FIFO; ts_unread_
 * key's LIFO sits on top (the funnel's contract). */
static int fifo[32];
static int fifo_n;			/* the queued count */
static int fifo_head;			/* the pop index (a ring) */
/* The pushback LIFO (ts_unread_key): on top of the FIFO - the
 * ULTRIX/VMS pattern. */
static int pushed[8];
static int npush = 0;

int	TS_COLS = 80;			/* The real values come from the */
int	TS_LINES = 24;			/* opened window's geometry      */

/* THE SCREEN-BAR MENUS (the classic Intuition strip): seven menus,
 * the items INJECT their key sequences into the backend's FIFO -
 * "as if the user had pressed the key directly" (a ^K-L pick queues
 * ^K then L: the core processes them exactly as keyboard input,
 * the macro recorder included). The labels render left-aligned and
 * the shortcuts right-aligned via the two-element IntuiText chain. */
/* The menudata sentinels: nkeys values that mean "not a key
 * injection" - the separator renders as the classic thin disabled
 * bar (unpickable), the About opens the native requester. */
#define MENU_SEP	(-1)
#define MENU_ABOUT	(-2)
struct menudata {
	char		*label;
	char		*shortcut;
	int		nkeys;
	unsigned char	keys[2];
};

static struct menudata menu_proj[] = {
	{ "Load new",		"^K-L",	2, { 0x0B, 'L' } },
	{ "Change name",	"^K-N",	2, { 0x0B, 'N' } },
	{ "Change mode",	"^K-F",	2, { 0x0B, 'F' } },
	{ "Information",	"^K-I",	2, { 0x0B, 'I' } },
	{ "Save, Resume",	"^K-S",	2, { 0x0B, 'S' } },
	{ "Save, Exit",		"^K-X",	2, { 0x0B, 'X' } },
	{ "Save, Load new",	"^K-D",	2, { 0x0B, 'D' } },
	{ "Help",		"^J",	1, { 0x0A, 0 } },
	{ "Abort & Quit",	"^K-Q",	2, { 0x0B, 'Q' } },
	{ "",			"",	MENU_SEP, { 0, 0 } },
	{ "About",		"",	MENU_ABOUT, { 0, 0 } },
	{ NULL, NULL, 0, { 0, 0 } }
};
static struct menudata menu_goto[] = {
	{ "Start of file",	"^Q-R",	2, { 0x11, 'R' } },
	{ "End of file",	"^Q-C",	2, { 0x11, 'C' } },
	{ "Start of line",	"^Q-S",	2, { 0x11, 'S' } },
	{ "End of line",	"^Q-D",	2, { 0x11, 'D' } },
	{ "Line number",	"^Q-I",	2, { 0x11, 'I' } },
	{ "Screen down",	"^C",	1, { 0x03, 0 } },
	{ "Screen up",		"^R",	1, { 0x12, 0 } },
	{ NULL, NULL, 0, { 0, 0 } }
};
static struct menudata menu_edit[] = {
	{ "Erase right",	"^G",	1, { 0x07, 0 } },
	{ "Erase left",		"DEL, BS", 1, { 0x7F, 0 } },
	{ "Erase word",		"^T",	1, { 0x14, 0 } },
	{ "Erase to EOL",	"^Q-Y",	2, { 0x11, 'Y' } },
	{ "Erase line",		"^Y",	1, { 0x19, 0 } },
	{ "Unerase",		"^U",	1, { 0x15, 0 } },
	{ "Insert line",	"^N",	1, { 0x0E, 0 } },
	{ "Insert symbol",	"^P",	1, { 0x10, 0 } },
	{ "Show symbols",	"^O-D",	2, { 0x0F, 'D' } },
	{ "Reformat",		"^B",	1, { 0x02, 0 } },
	{ NULL, NULL, 0, { 0, 0 } }
};
static struct menudata menu_format[] = {
	{ "Tab width",		"^O-T",	2, { 0x0F, 'T' } },
	{ "Right margin",	"^O-R",	2, { 0x0F, 'R' } },
	{ "Margin release",	"^O-X",	2, { 0x0F, 'X' } },
	{ "Paste mode",		"^Q-P",	2, { 0x11, 'P' } },
	{ "Overwrite mode",	"^Q-V",	2, { 0x11, 'V' } },
	{ NULL, NULL, 0, { 0, 0 } }
};
static struct menudata menu_block[] = {
	{ "Mark begin",		"^K-B",	2, { 0x0B, 'B' } },
	{ "Mark end",		"^K-K",	2, { 0x0B, 'K' } },
	{ "Copy",		"^K-C",	2, { 0x0B, 'C' } },
	{ "Move",		"^K-V",	2, { 0x0B, 'V' } },
	{ "Hide",		"^K-H",	2, { 0x0B, 'H' } },
	{ "Erase",		"^K-Y",	2, { 0x0B, 'Y' } },
	{ "Read from file",	"^K-R",	2, { 0x0B, 'R' } },
	{ "Write to file",	"^K-W",	2, { 0x0B, 'W' } },
	{ NULL, NULL, 0, { 0, 0 } }
};
static struct menudata menu_search[] = {
	{ "Find",		"^Q-F",	2, { 0x11, 'F' } },
	{ "Find next",		"^L",	1, { 0x0C, 0 } },
	{ "Replace",		"^Q-A",	2, { 0x11, 'A' } },
	{ NULL, NULL, 0, { 0, 0 } }
};
static struct menudata menu_macro[] = {
	{ "Record start/stop",	"^Q-M",	2, { 0x11, 'M' } },
	{ "Replay parameter",	"^Q-E",	2, { 0x11, 'E' } },
	{ "Replay once",	"^V",	1, { 0x16, 0 } },
	{ NULL, NULL, 0, { 0, 0 } }
};

static char		*menu_titles[7] = { "Project  ", "Goto  ", "Edit  ",
				"Format  ", "Block  ", "Search  ", "Macro  " };
static struct menudata	*menu_items[7] = { menu_proj, menu_goto,
				menu_edit, menu_format, menu_block,
				menu_search, menu_macro };
#define MENU_COUNT	7
#define ITEM_MAX	11		/* the Project menu's size (9 + the
					 * separator + About) - was 10 (the
					 * Edit menu): the About item at
					 * index 10 wrote past the_mitems'
					 * end (the gate cannot catch an
					 * out-of-bounds static write) */
#define ITEM_H_PAD	2		/* the item box's vertical pad */

static struct Menu	the_menus[MENU_COUNT];
static struct MenuItem	the_mitems[MENU_COUNT][ITEM_MAX];
static struct IntuiText	the_mtexts[MENU_COUNT][ITEM_MAX][2];
static char		the_sep_text[96];	/* the separator's dash run */

static void the_fatal (char *why);
static void the_geometry (void);
static void the_style (unsigned attr);
static void paint (int w, char *s, int len, unsigned attr);
static void run_flush (void);
static void the_block (int w, int row, int col);
static void cursor_covered (int w, int row, int col1, int col2);
static void draw_cursor (void);
static void the_blit (int sync);
static void the_reveal (int skip);
static void the_touch_rows (int y1, int y2);
static void fifo_push (int k);
static void the_pump (int block);
static void the_translate (UWORD code, ULONG qual, struct InputEvent *ie);
static void build_menus (void);
static void the_about (void);
static int n_menuwidth;

/* #######################################################################
 * static void build_menus (void)
 * purpose:
 *     Compose the menu strip from the data tables: each menu's
 *     pull-down width from its widest label+shortcut row, each
 *     item's select box and its two-element IntuiText chain (the
 *     label left-aligned, the shortcut right-aligned), the strip
 *     titles laid out with the running-LeftEdge idiom - then
 *     SetMenuStrip onto the window (the strip renders in the
 *     screen's title bar; the bar stays draggable).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Topaz is monospaced: the pixel widths are the character
 *     counts times tf_XSize. SelectFill = NULL gives Intuition's
 *     standard inverse highlight. Re-runnable (the re-init path):
 *     the structs are static and simply re-filled.
 * ####################################################################### */
static void build_menus (void)
{
	int	m;
	int	i;
	int	wpx;
	int	runx;
	int	itemh;
	struct MenuItem *items;
	struct IntuiText *texts;

	itemh = the_font->tf_YSize + ITEM_H_PAD;
	runx = 0;
	for (m = 0; m < MENU_COUNT; m++)
	{
		/* The pull-down's width: the widest label + gap +
		 * shortcut, in pixels. */
		wpx = 0;
		for (i = 0; menu_items[m][i].label != NULL; i++)
		{
			n_menuwidth = (int) strlen (menu_items[m][i].label)
				+ (int) strlen (menu_items[m][i].shortcut)
				+ 4;
			if (n_menuwidth * (int) the_font->tf_XSize > wpx)
			{
				wpx = n_menuwidth * (int) the_font->tf_XSize;
			}
		}
		items = the_mitems[m];
		for (i = 0; menu_items[m][i].label != NULL; i++)
		{
			items[i].NextItem =
				(menu_items[m][i + 1].label != NULL)
				? &items[i + 1] : NULL;
			items[i].LeftEdge = 0;
			items[i].TopEdge = (WORD) (i * itemh);
			items[i].Width = (WORD) wpx;
			items[i].MutualExclude = 0;
			items[i].Command = 0;
			items[i].SubItem = NULL;
			items[i].NextSelect = 0;
			texts = &the_mtexts[m][i][0];
			if (menu_items[m][i].nkeys == MENU_SEP)
			{
				/* The classic separator: a DISABLED text
				 * item whose label is a run of dashes
				 * spanning the pull-down - the SAME
				 * rendering machinery as the working
				 * items, so it cannot fail to draw,
				 * and the disabled item's ghost
				 * pattern over the run gives the
				 * dithered Workbench bar. (The
				 * Border-fill route rendered nothing
				 * on the target - abandoned after two
				 * strikes.) */
				int	d;

				for (d = 0;
				     d < (wpx - 8)
					/ (int) the_font->tf_XSize
				     && d < (int) sizeof (the_sep_text) - 1;
				     d++)
				{
					the_sep_text[d] = '-';
				}
				the_sep_text[d] = 0;
				items[i].Height = (WORD) itemh;
				items[i].Flags = ITEMTEXT;	/* disabled:
								 * unpickable,
								 * ghosted */
				texts[0].NextText = NULL;
				texts[0].DrawMode = JAM2;
				texts[0].FrontPen = 0;
				texts[0].BackPen = 1;
				texts[0].LeftEdge = 4;
				texts[0].TopEdge =
					(itemh - the_font->tf_YSize) / 2;
				texts[0].IText = (UBYTE *) the_sep_text;
				items[i].ItemFill = (APTR) texts;
				items[i].SelectFill = NULL;
				continue;
			}
			items[i].Height = (WORD) itemh;
			items[i].Flags = ITEMTEXT | ITEMENABLED | HIGHCOMP;
			items[i].ItemFill = (APTR) texts;
			items[i].SelectFill = NULL;
			texts[0].NextText = &texts[1];
			texts[0].DrawMode = JAM2;
			texts[0].FrontPen = 0;
			texts[0].BackPen = 1;
			texts[0].LeftEdge = 4;
			texts[0].TopEdge = (itemh - the_font->tf_YSize) / 2;
			texts[0].IText = (UBYTE *) menu_items[m][i].label;
			texts[1].NextText = NULL;
			texts[1].DrawMode = JAM2;
			texts[1].FrontPen = 0;
			texts[1].BackPen = 1;
			texts[1].LeftEdge = wpx
				- ((int) strlen (menu_items[m][i].shortcut) + 1)
				* (int) the_font->tf_XSize;
			texts[1].TopEdge = (itemh - the_font->tf_YSize) / 2;
			texts[1].IText =
				(UBYTE *) menu_items[m][i].shortcut;
		}
		the_menus[m].NextMenu =
			(m + 1 < MENU_COUNT) ? &the_menus[m + 1] : NULL;
		the_menus[m].LeftEdge = (WORD) runx;
		the_menus[m].TopEdge = 0;	/* Intuition uses the bar */
		the_menus[m].Width = (WORD) (TextLength (rp,
			menu_titles[m], (long) strlen (menu_titles[m]))
			+ 8);
		the_menus[m].Height = (WORD) itemh;
		the_menus[m].Flags = MENUENABLED;
		the_menus[m].MenuName = (BYTE *) menu_titles[m];
		the_menus[m].FirstItem = items;
		runx += the_menus[m].Width;
	}
	SetMenuStrip (the_window, &the_menus[0]);
}
/* #######################################################################
 * static void the_about (void)
 * purpose:
 *     The Project menu's About: the V36 system requester (modal
 *     over whatever state the core is parked in - the EasyRequest
 *     machinery runs its own input loop, the parked read simply
 *     waits) with the version line and the project URL, one OK
 *     gadget.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The version comes from version.h (tsrev - the same string
 *     the info screen shows; the Makefile dependency keeps the
 *     object honest across version bumps). No key injection: the
 *     core's parked read and state are untouched.
 * ####################################################################### */
static void the_about (void)
{
	struct EasyStruct	es;
	APTR			args[1];

	es.es_StructSize = (ULONG) sizeof (struct EasyStruct);
	es.es_Flags = 0;
	es.es_Title = (UBYTE *) "About TextStar";
	es.es_TextFormat = (UBYTE *)
		"TextStar Version %s (Amiga)\nhttps://github.com/egrath/ts";
	es.es_GadgetFormat = (UBYTE *) "OK";
	args[0] = (APTR) tsrev;			/* the %s: a char pointer */
	EasyRequestArgs (the_window, &es, NULL, args);
}
/* #######################################################################
 * static void the_fatal (char *why)
 * purpose:
 *     The backend's dead end: give the terminal back (best
 *     effort), report on the launching console, exit.
 * returns:
 *     Never.
 * parameters:
 *     char *why: the failure, for the console message.
 * ####################################################################### */
static void the_fatal (char *why)
{
	ts_term_done ();
	Printf ("TextStar: cannot set up the display (%s)\n",
		(LONG) why);
	exit (5);
}
/* #######################################################################
 * static void the_geometry (void)
 * purpose:
 *     Derive the editor's geometry from the opened window and its
 *     font, and lay the five window regions onto the cells. The
 *     status line owns row 0, the ruler row 1, the edit window
 *     rows 2..2+editlines-1; the prompt overlaps the edit's first
 *     row (the curses geometry).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
static void the_geometry (void)
{
	int	w;
	int	cells;

	TS_COLS = the_window->Width / the_font->tf_XSize;
	TS_LINES = the_window->Height / the_font->tf_YSize;
	editlines = TS_LINES - helplines - 2;	/* status line + ruler */

	rorg[TS_WIN_STATUS] = 0;
	rorg[TS_WIN_RULER] = 1;
	rorg[TS_WIN_EDIT] = 2;
	rorg[TS_WIN_PROMPT] = 2;	/* overlaps the edit row 0 */
	wrow[TS_WIN_STATUS] = 0;
	wrow[TS_WIN_RULER] = 0;
	wrow[TS_WIN_EDIT] = 0;
	wrow[TS_WIN_PROMPT] = 0;
	wcol[TS_WIN_STATUS] = 0;
	wcol[TS_WIN_RULER] = 0;
	wcol[TS_WIN_EDIT] = 0;
	wcol[TS_WIN_PROMPT] = 0;
	wattr[TS_WIN_STATUS] = TS_ATTR_NORMAL;
	wattr[TS_WIN_RULER] = TS_ATTR_NORMAL;
	wattr[TS_WIN_EDIT] = TS_ATTR_NORMAL;
	wattr[TS_WIN_PROMPT] = TS_ATTR_NORMAL;

	/* The cell shadows (see the state block): one row for the
	 * single-row regions, editlines for the edit window. The
	 * re-init path frees the old pair first. */
	wrows[TS_WIN_STATUS] = 1;
	wrows[TS_WIN_RULER] = 1;
	wrows[TS_WIN_EDIT] = editlines;
	wrows[TS_WIN_PROMPT] = 1;
	wrows[TS_WIN_HELP] = 0;		/* never created, never shadowed */
	for (w = 0; w < TS_WIN_COUNT; w++)
	{
		if (shadow_c[w] != NULL)
		{
			free (shadow_c[w]);
			shadow_c[w] = NULL;
		}
		if (shadow_a[w] != NULL)
		{
			free (shadow_a[w]);
			shadow_a[w] = NULL;
		}
		dirty[w] = 0;
		cells = wrows[w] * TS_COLS;
		if (cells <= 0)
		{
			continue;
		}
		shadow_c[w] = (char *) malloc ((size_t) cells);
		shadow_a[w] = (unsigned *) malloc ((size_t) cells
			* sizeof (unsigned));
		if (shadow_c[w] == NULL || shadow_a[w] == NULL)
		{
			the_fatal ("out of memory (the cell shadow)");
		}
		memset (shadow_c[w], ' ', (size_t) cells);
		memset (shadow_a[w], 0, (size_t) cells * sizeof (unsigned));
	}
}
/* #######################################################################
 * static void the_style (unsigned attr)
 * purpose:
 *     Make the RastPort render the TS_ATTR_* bits: BOLD and
 *     UNDERLINE through the V36 soft styles (the system renders
 *     them algorithmically - FSF_BOLD is the classic one-pixel
 *     overprint), REVERSE through a pen swap.
 * returns:
 *     Nothing.
 * parameters:
 *     unsigned attr: the TS_ATTR_* bits.
 * notes:
 *     The soft-style enable mask comes from AskSoftStyle() once
 *     (it only changes with the font); the redundant-call check
 *     keeps the per-cell writes cheap.
 * ####################################################################### */
static unsigned long cur_style = 0xFFFFFFFF;
static unsigned cur_ink = 0xFFFFFFFF;

static void the_style (unsigned attr)
{
	unsigned long	st;
	unsigned	ink;

	st = 0;
	if (attr & TS_ATTR_BOLD)
	{
		st |= FSF_BOLD;
	}
	if (attr & TS_ATTR_UL)
	{
		st |= FSF_UNDERLINED;
	}
	if (st != cur_style)
	{
		SetSoftStyle (&orp, st, softmask);
		cur_style = st;
	}
	ink = (attr & TS_ATTR_REV) ? 0 : 1;
	if (ink != cur_ink)
	{
		if (attr & TS_ATTR_REV)
		{
			SetAPen (&orp, 0);
			SetBPen (&orp, 1);
		}
		else
		{
			SetAPen (&orp, 1);
			SetBPen (&orp, 0);
		}
		SetDrMd (&orp, JAM2);
		cur_ink = ink;
	}
}
/* #######################################################################
 * static void paint (int w, char *s, int len, unsigned attr)
 * purpose:
 *     Draw a run of cells: split at newline bytes exactly as
 *     curses' waddstr does (the '\n' advances the row), clip at
 *     the width, and draw each segment with one Text() call at
 *     the tracked cell coordinates.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     char *s: the bytes.
 *     int len: how many.
 *     unsigned attr: the TS_ATTR_* bits for THIS run.
 * notes:
 *     Text() places the BASELINE at the y coordinate; the cell's
 *     baseline comes from the font's tf_Baseline. Drawing is
 *     immediate on the SMART_REFRESH window - the ts_update/
 *     ts_flush pair has nothing to batch (the cursor is the only
 *     deferred part, drawn at flush).
 * ####################################################################### */
/* #######################################################################
 * static void run_flush (void)
 * purpose:
 *     Draw the pending run (ONE Move+Text for the whole batch of
 *     collected cells) and arm its dirty band. Called at every
 *     non-contiguous moment and every visible point: the blit,
 *     the cursor block, the clears, the reveal, the read.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The shadow record and the cursor-covering report already
 *     happened at APPEND time (see paint) - the flush is the
 *     graphics draw only.
 * ####################################################################### */
static void run_flush (void)
{
	long	x;
	long	y;

	if (!pend_live)
	{
		return;
	}
	pend_live = 0;
	if (!term_ok || pend_n == 0)
	{
		return;
	}
	the_style (pend_attr);
	the_touch_rows ((rorg[pend_w] + pend_row) * the_font->tf_YSize,
		(rorg[pend_w] + pend_row) * the_font->tf_YSize
		+ the_font->tf_YSize - 1);
	x = (long) (pend_col * the_font->tf_XSize);
	y = (long) ((rorg[pend_w] + pend_row) * the_font->tf_YSize
		+ the_font->tf_Baseline);
	Move (&orp, x, y);
	Text (&orp, pend_buf, (long) pend_n);
}
/* #######################################################################
 * static void paint (int w, char *s, int len, unsigned attr)
 * purpose:
 *     Draw a run of cells: split at newline bytes exactly as
 *     curses' waddstr does (the '\n' advances the row), clip at
 *     the width - and COLLECT the cells into the pending run
 *     instead of drawing each one (see the state block): the
 *     graphics draw happens at the flush points.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     char *s: the bytes.
 *     int len: how many.
 *     unsigned attr: the TS_ATTR_* bits for THIS run.
 * notes:
 *     The waddstr control set: '\n' advances the row (after
 *     flushing the run - it belongs to the old row), '\b' moves
 *     the tracked column left, '\r' returns to column 0 - all
 *     three flush the pending run (a moved cursor means the run's
 *     cells are no longer contiguous). A paint that would write
 *     past the region's row count is dropped (the row-clip guard:
 *     the shadow's allocation must never be exceeded).
 * ####################################################################### */
static void paint (int w, char *s, int len, unsigned attr)
{
	int	run;
	int	seg;
	int	i;

	if (!term_ok)
	{
		return;
	}
	while (len > 0)
	{
		if (s[0] == '\b')		/* waddstr's control set: a */
		{				/* cursor move, never a glyph */
			run_flush ();		/* a moved cursor: the run's
						 * cells stop being
						 * contiguous */
			if (wcol[w] > 0)	/* (the prompts' "N\b" trick: */
			{			/* the cursor sits ON the N) */
				wcol[w]--;
			}
			s++;
			len--;
			continue;
		}
		if (s[0] == '\r')
		{
			run_flush ();
			wcol[w] = 0;
			s++;
			len--;
			continue;
		}
		run = 0;
		while (run < len && s[run] != '\n' && s[run] != '\b'
			&& s[run] != '\r')
		{
			run++;
		}
		seg = run;
		if (seg > TS_COLS - wcol[w])
		{
			seg = TS_COLS - wcol[w];	/* clip at the edge */
		}
		if (seg > 0 && wrow[w] < wrows[w])	/* the row-clip guard:
							 * the shadow's
							 * allocation must
							 * never be exceeded */
		{
			/* THE COLLECTOR: a contiguous, same-attr append
			 * extends the pending run; anything else flushes
			 * it first and starts a new one. */
			if (pend_live && (pend_w != w || pend_row != wrow[w]
				|| pend_attr != attr
				|| pend_col + pend_n != wcol[w]))
			{
				run_flush ();
			}
			if (!pend_live)
			{
				pend_w = w;
				pend_row = wrow[w];
				pend_col = wcol[w];
				pend_attr = attr;
				pend_n = 0;
				pend_live = 1;
			}
			cursor_covered (w, wrow[w], wcol[w], wcol[w] + seg);
			for (i = 0; i < seg; i++)
			{
				pend_buf[pend_n + i] = s[i];
				/* The cell shadow record (the ts_touch
				 * reveal's source) - at APPEND time:
				 * the shadow is current before any
				 * draw. */
				shadow_c[w][wrow[w] * TS_COLS + wcol[w] + i]
					= s[i];
				shadow_a[w][wrow[w] * TS_COLS + wcol[w] + i]
					= attr;
			}
			pend_n += seg;
			wcol[w] += seg;
		}
		s += run;
		len -= run;
		if (len > 0 && s[0] == '\n')	/* the row advance */
		{
			run_flush ();			/* the run belongs to
							 * the old row */
			wrow[w]++;			/* waddstr's row advance */
			wcol[w] = 0;
			s++;
			len--;
		}
	}
}
/* #######################################################################
 * static void the_block (int w, int row, int col)
 * purpose:
 *     The COMPLEMENT rect over one cell - the cursor block's
 *     both directions (draw and undraw are the same call).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the window whose region the row counts from.
 *     int row, int col: the cell (window-relative).
 * ####################################################################### */
static void the_block (int w, int row, int col)
{
	long	x;
	long	y;

	run_flush ();			/* the cursor's cell may sit in
					 * a pending run */
	/* The edge clamps: the tracked column can stand one PAST the
	 * last cell (a paint that ran to the row's end); a RectFill
	 * there on the layer-less offscreen would write PAST the
	 * raster's row - the memory-corruption class. */
	if (col >= TS_COLS)
	{
		col = TS_COLS - 1;
	}
	if (row < 0)
	{
		row = 0;
	}
	if (row >= wrows[w])
	{
		row = wrows[w] - 1;
	}
	x = (long) (col * the_font->tf_XSize);
	y = (long) ((rorg[w] + row) * the_font->tf_YSize);
	the_touch_rows (y, y + the_font->tf_YSize - 1);
	SetDrMd (&orp, COMPLEMENT);
	RectFill (&orp, x, y,
		x + the_font->tf_XSize - 1,
		y + the_font->tf_YSize - 1);
	SetDrMd (&orp, JAM2);
}
/* #######################################################################
 * static void draw_cursor (void)
 * purpose:
 *     Put the cursor block at the LOGICAL cursor (cwin/crow/ccol
 *     - the core's last ts_set_cursor), undrawing a block that
 *     moved: a block a paint covered is NOT complemented back
 *     (that would invert a normal cell) - the paint consumed it.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The curses contract in backend form: the cursor materializes
 *     at the calls where the hardware cursor would appear - the
 *     ts_refresh of an editing surface and ts_cursor_visible(1)
 *     after a display cycle (the cycle ends with visible(1) AFTER
 *     the flush, so drawing at flush time never sees the flag).
 *     The POSITION is the tracked window cursor - curses' one-
 *     per-window cursor, advanced by every paint.
 *     No undraw bookkeeping beyond painted_over: a paint that
 *     covers the drawn cell consumes the block.
 * ####################################################################### */
static void draw_cursor (void)
{
	if (!term_ok || !curvis)
	{
		return;
	}
	if (drawn)
	{
		if (dwin == cwin && drow == wrow[cwin] && dcol == wcol[cwin])
		{
			return;				/* already there */
		}
		if (painted_over)
		{
			painted_over = 0;		/* the paint ate it */
		}
		else
		{
			the_block (dwin, drow, dcol);	/* undraw */
		}
		drawn = 0;
	}
	/* The CURSES SEMANTICS: the cursor sits at the cursor-owning
	 * window's tracked position - the same state the paints
	 * advance (the prompt's echo moves it; display() sets it
	 * explicitly before its flush). */
	the_block (cwin, wrow[cwin], wcol[cwin]);
	dwin = cwin;
	drow = wrow[cwin];
	dcol = wcol[cwin];
	drawn = 1;
}
/* #######################################################################
 * static void cursor_covered (int w, int row, int col1, int col2)
 * purpose:
 *     The painted-over bookkeeping: a paint that covers the drawn
 *     cursor cell must stop the undraw (see draw_cursor). One row
 *     of cells at a time - paint()/ts_clrtoeol()/ts_erase() report
 *     their rectangles here.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the painted window.
 *     int row: the window-relative row.
 *     int col1, int col2: the covered columns (col2 exclusive).
 * ####################################################################### */
static void cursor_covered (int w, int row, int col1, int col2)
{
	int	abs_row;
	int	cell_row;

	if (!drawn || painted_over)
	{
		return;
	}
	abs_row = rorg[w] + row;
	cell_row = rorg[dwin] + drow;
	if (abs_row == cell_row && dcol >= col1 && dcol < col2)
	{
		painted_over = 1;
	}
}
/* #######################################################################
 * void ts_term_init (void)
 * purpose:
 *     Bring the display up: the libraries, the custom screen
 *     (monochrome, topaz 8 - a ROM font - with its title bar
 *     DRAGGABLE: the standard custom-screen chrome, the drag bar
 *     plus the depth gadget), the borderless window BELOW the bar,
 *     font, the soft-style mask, and the editor geometry.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     PAL first (640x256 = 80x32 cells), NTSC (640x200 = 80x25)
 *     as the fallback. The screen's TITLE BAR stays visible (the
 *     drag bar - the screen pulls down / pushes behind Workbench
 *     like any custom-screen application); the window sits BELOW
 *     it (TopEdge = BarHeight+1), so the geometry self-adjusts.
 *     Re-runnable
 *     (ts_term_recover re-enters here after a shell-out): every
 *     object is guarded.
 * ####################################################################### */
void ts_term_init (void)
{
	static struct NewScreen ns;
	static struct NewWindow nw;

	IntuitionBase = (struct IntuitionBase *)
		OpenLibrary ((STRPTR) "intuition.library", 36L);
	if (IntuitionBase == NULL)
	{
		the_fatal ("intuition.library v36");
	}
	GfxBase = (struct GfxBase *) OpenLibrary ((STRPTR) "graphics.library", 36L);
	if (GfxBase == NULL)
	{
		the_fatal ("graphics.library v36");
	}
	KeymapBase = OpenLibrary ((STRPTR) "keymap.library", 36L);
	if (KeymapBase == NULL)
	{
		the_fatal ("keymap.library v36");
	}
	/* dos.library: the vbcc startup already opened it (DOSBase is
	 * the C library's own); nothing to open, nothing to close. */

	ns.LeftEdge = 0;
	ns.TopEdge = 0;
	ns.Width = 640;
	ns.Height = 256;			/* PAL; NTSC falls back below */
	ns.Depth = 1;				/* monochrome - the editor is */
	ns.DetailPen = 0;
	ns.BlockPen = 1;
	ns.ViewModes = HIRES;
	ns.Type = CUSTOMSCREEN;		/* no SCREENQUIET: the drag
					 * bar (title + depth gadget)
					 * is the point */
	ns.Font = &topaz;
	ns.DefaultTitle = (UBYTE *) "TextStar";
	ns.Gadgets = NULL;
	ns.CustomBitMap = NULL;
	the_screen = OpenScreen (&ns);
	if (the_screen == NULL)
	{
		ns.Height = 200;		/* NTSC: 80x25 cells */
		the_screen = OpenScreen (&ns);
	}
	if (the_screen == NULL)
	{
		the_fatal ("OpenScreen (custom screen)");
	}

	nw.LeftEdge = 0;
	nw.TopEdge = the_screen->BarHeight + 1;	/* below the drag bar */
	nw.Width = the_screen->Width;
	nw.Height = the_screen->Height
		- (the_screen->BarHeight + 1);
	nw.DetailPen = -1;
	nw.BlockPen = -1;
	nw.IDCMPFlags = IDCMP_RAWKEY | IDCMP_MENUPICK;
	nw.Flags = BORDERLESS | SMART_REFRESH | NOCAREREFRESH
		| ACTIVATE;		/* no RMBTRAP: the right button
					 * opens the menu strip */
	nw.FirstGadget = NULL;
	nw.CheckMark = NULL;
	nw.Title = (UBYTE *) NULL;
	nw.Screen = the_screen;
	nw.BitMap = NULL;
	nw.MinWidth = 100;
	nw.MinHeight = 45;
	nw.MaxWidth = the_screen->Width;
	nw.MaxHeight = the_screen->Height
		- (the_screen->BarHeight + 1);
	nw.Type = CUSTOMSCREEN;
	the_window = OpenWindow (&nw);
	if (the_window == NULL)
	{
		the_fatal ("OpenWindow");
	}
	rp = the_window->RPort;		/* the BLIT target only - all
					 * drawing goes to &orp (the
					 * backing bitmap below) */

	the_font = OpenFont (&topaz);
	if (the_font == NULL)
	{
		the_fatal ("OpenFont (topaz 8)");
	}

	/* THE BACKING BITMAP (the virtual-screen model): all drawing
	 * lands on this layer-less rastport - the intermediate states
	 * (a clrtoeol's blank before the repaint - the ruler's
	 * per-keystroke flash) never reach the display, and the
	 * per-call layer locking of the window rastport (the slow
	 * path on a 7MHz 68000) disappears. The physical window
	 * receives ONE BltBitMapRastPort per flush - the
	 * wnoutrefresh/doupdate contract. V36 primitives only:
	 * InitBitMap/AllocRaster, not the V39 AllocBitMap. Re-runnable
	 * (ts_term_recover): the old plane is freed first. */
	if (obm != NULL)
	{
		if (obm->Planes[0] != NULL)
		{
			FreeRaster (obm->Planes[0], obm_w, obm_h);
		}
		FreeMem (obm, (long) sizeof (struct BitMap));
		obm = NULL;
	}
	obm = (struct BitMap *) AllocMem ((long) sizeof (struct BitMap),
		MEMF_CLEAR);
	if (obm == NULL)
	{
		the_fatal ("out of memory (the backing bitmap)");
	}
	InitBitMap (obm, 1, the_window->Width, the_window->Height);
	obm_w = the_window->Width;		/* FreeRaster's exact sizes */
	obm_h = the_window->Height;
	obm->Planes[0] = AllocRaster (the_window->Width,
		the_window->Height);
	if (obm->Planes[0] == NULL)
	{
		the_fatal ("out of memory (the backing raster)");
	}
	InitRastPort (&orp);
	orp.BitMap = obm;
	SetFont (&orp, the_font);
	softmask = AskSoftStyle (&orp);
	cur_style = 0xFFFFFFFF;			/* force the first set */
	cur_ink = 0xFFFFFFFF;

	the_geometry ();
	build_menus ();
	SetAPen (&orp, 0);	SetDrMd (&orp, JAM1);
	RectFill (&orp, 0, 0, (long) the_window->Width - 1,
		(long) the_window->Height - 1);	/* a blank board */
	the_touch_rows (0, (int) the_window->Height - 1);
	SetDrMd (&orp, JAM2);
	cur_ink = 0xFFFFFFFF;
	term_ok = 1;
}
/* #######################################################################
 * void ts_term_layout (void)
 * purpose:
 *     The geometry re-creation hook (toggle_help on the other
 *     backends). Amiga: a no-op - the help overlay renders inside
 *     the same window and the core's repaints restore it.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void ts_term_layout (void)
{
}
/* #######################################################################
 * void ts_term_resize (void)
 * purpose:
 *     No-op: the screen is a fixed-size custom screen (640x256 PAL /
 *     640x200 NTSC) - Intuition delivers no resize events for it, so
 *     the op never fires. Part of the ts_ surface for the curses
 *     backends' terminal-resize support.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void ts_term_resize (void)
{
}
/* #######################################################################
 * void ts_term_done (void)
 * purpose:
 *     Give the display back: the window, the screen, the font,
 *     the libraries - each guarded, so the call is idempotent and
 *     safe from the error paths (the_fatal) and ts_term_recover.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void ts_term_done (void)
{
	term_ok = 0;
	{
		int	w;

		for (w = 0; w < TS_WIN_COUNT; w++)
		{
			if (shadow_c[w] != NULL)
			{
				free (shadow_c[w]);
				shadow_c[w] = NULL;
			}
			if (shadow_a[w] != NULL)
			{
				free (shadow_a[w]);
				shadow_a[w] = NULL;
			}
			dirty[w] = 0;
		}
	}
	/* The backing bitmap goes before the window (the remembered
	 * sizes serve FreeRaster's demand for the exact w/h). */
	if (obm != NULL)
	{
		if (obm->Planes[0] != NULL)
		{
			FreeRaster (obm->Planes[0], obm_w, obm_h);
		}
		FreeMem (obm, (long) sizeof (struct BitMap));
		obm = NULL;
	}
	if (the_window != NULL)
	{
		ClearMenuStrip (the_window);	/* before the close: the
						 * strip's contract */
		CloseWindow (the_window);
		the_window = NULL;
	}
	if (the_screen != NULL)
	{
		CloseScreen (the_screen);
		the_screen = NULL;
	}
	if (the_font != NULL)
	{
		CloseFont (the_font);
		the_font = NULL;
	}
	if (KeymapBase != NULL)
	{
		CloseLibrary (KeymapBase);
		KeymapBase = NULL;
	}
	if (GfxBase != NULL)
	{
		CloseLibrary ((struct Library *) GfxBase);
		GfxBase = NULL;
	}
	if (IntuitionBase != NULL)
	{
		CloseLibrary ((struct Library *) IntuitionBase);
		IntuitionBase = NULL;
	}
	/* DOSBase stays: the startup.o owns it (see the base block) */
}
/* #######################################################################
 * void ts_term_recover (void)
 * purpose:
 *     Re-enter after a shell-out: do_shell tears the display down
 *     before running the command (the 1995 endwin/system shape);
 *     on Amiga the full ts_term_init re-opens everything (the
 *     bases were closed, so the guards hold).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
void ts_term_recover (void)
{
	if (!term_ok)
	{
		ts_term_init ();
	}
}
/* #######################################################################
 * void ts_set_cursor (int w, int row, int col)
 * purpose:
 *     Position window w's tracked cursor (0-based cell coords).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int row, int col: the 0-based position.
 * notes:
 *     Clamped into the region: a logical cursor beyond the last
 *     column must not draw outside the window.
 * ####################################################################### */
void ts_set_cursor (int w, int row, int col)
{
	int	rows;

	if (w == TS_WIN_STATUS || w == TS_WIN_RULER)
	{
		rows = 1;
	}
	else
	{
		rows = editlines;
	}
	if (row < 0)
	{
		row = 0;
	}
	if (row >= rows)
	{
		row = rows - 1;
	}
	if (col < 0)
	{
		col = 0;
	}
	if (col >= TS_COLS)
	{
		col = TS_COLS - 1;
	}
	wrow[w] = row;
	wcol[w] = col;
	/* The cursor's owner - the curses "which window's cursor the
	 * refreshes place" discipline: display() ends with the edit
	 * window, a prompt with the prompt window. */
	cwin = w;
}
/* #######################################################################
 * void ts_attr_set (int w, unsigned attr) / ts_attr_on / ts_attr_off
 * purpose:
 *     The per-window attribute state - the model the other
 *     backends use: the state is remembered per window and worn
 *     by the ts_addch/ts_addstr writes.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_attr_set (int w, unsigned attr)
{
	wattr[w] = attr;
}
void ts_attr_on (int w, unsigned attr)
{
	wattr[w] |= attr;
}
void ts_attr_off (int w, unsigned attr)
{
	wattr[w] &= ~attr;
}
/* #######################################################################
 * void ts_addch (int w, int ch) / ts_addstr (int w, char *s)
 * purpose:
 *     Write wearing the window's attr state (see paint).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int ch / char *s: the cell byte(s).
 * ####################################################################### */
void ts_addch (int w, int ch)
{
	char	c;

	c = (char) (ch & 0xFF);
	paint (w, &c, 1, wattr[w]);
}
void ts_addstr (int w, char *s)
{
	paint (w, s, (int) strlen (s), wattr[w]);
}
/* #######################################################################
 * void ts_put_cell (int w, int ch, unsigned attr)
 * purpose:
 *     One cell with an EXPLICIT attribute, ignoring the state -
 *     the composed per-cell cases (the block highlight, the bold
 *     [EOF] marker, the reverse ruler).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int ch: the character.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_put_cell (int w, int ch, unsigned attr)
{
	char	c;

	c = (char) (ch & 0xFF);
	paint (w, &c, 1, attr);
}
/* #######################################################################
 * void ts_clrtoeol (int w)
 * purpose:
 *     Clear window w's row from the tracked cursor to the right
 *     edge, with the background.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     RectFill with pen 0 rather than ClearEOL(): the fill is the
 *     whole cell height and the pen is explicit (ClearEOL()'s
 *     pen semantics stay a probe item).
 * ####################################################################### */
void ts_clrtoeol (int w)
{
	long	y;

	run_flush ();			/* the cleared row's run goes first */
	if (!term_ok)
	{
		return;
	}
	cursor_covered (w, wrow[w], wcol[w], TS_COLS);
	/* The shadow record: the cleared cells become blanks. */
	{
		int	i;

		for (i = wcol[w]; i < TS_COLS; i++)
		{
			shadow_c[w][wrow[w] * TS_COLS + i] = ' ';
			shadow_a[w][wrow[w] * TS_COLS + i] = TS_ATTR_NORMAL;
		}
	}
	y = (long) ((rorg[w] + wrow[w]) * the_font->tf_YSize);
	the_touch_rows (y, y + the_font->tf_YSize - 1);
	SetAPen (&orp, 0);
	SetDrMd (&orp, JAM1);
	RectFill (&orp, (long) (wcol[w] * the_font->tf_XSize), y,
		(long) the_window->Width - 1,
		y + the_font->tf_YSize - 1);
	SetDrMd (&orp, JAM2);
	cur_ink = 0xFFFFFFFF;			/* the pens were touched */
}
/* #######################################################################
 * void ts_erase (int w)
 * purpose:
 *     Clear window w's whole region (one row for status/ruler/
 *     prompt, all edit rows for the edit window).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_erase (int w)
{
	int	rows;
	long	y1;
	long	y2;

	run_flush ();
	if (!term_ok)
	{
		return;
	}
	if (w == TS_WIN_EDIT)
	{
		rows = editlines;
	}
	else
	{
		rows = 1;
	}
	{
		int	r;

		for (r = 0; r < rows; r++)
		{
			cursor_covered (w, r, 0, TS_COLS);
			{
				int	c;

				for (c = 0; c < TS_COLS; c++)
				{
					shadow_c[w][r * TS_COLS + c] = ' ';
					shadow_a[w][r * TS_COLS + c]
						= TS_ATTR_NORMAL;
				}
			}
		}
	}
	y1 = (long) (rorg[w] * the_font->tf_YSize);
	y2 = y1 + (long) (rows * the_font->tf_YSize) - 1;
	the_touch_rows ((int) y1, (int) y2);
	SetAPen (&orp, 0);
	SetDrMd (&orp, JAM1);
	RectFill (&orp, 0, y1, (long) the_window->Width - 1, y2);
	SetDrMd (&orp, JAM2);
	cur_ink = 0xFFFFFFFF;
}
/* #######################################################################
 * void ts_rule (int w, unsigned attr)
 * purpose:
 *     A full-width rule at the window's tracked row: underscore
 *     cells on the monochrome screen (the other backends' line-
 *     drawing equivalent).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_rule (int w, unsigned attr)
{
	char	line[128];
	int	i;
	int	row;

	if (TS_COLS > (int) sizeof (line))
	{
		return;				/* cannot happen today */
	}
	for (i = 0; i < TS_COLS; i++)
	{
		line[i] = '_';
	}
	row = wrow[w];
	wcol[w] = 0;
	paint (w, line, TS_COLS, attr);
	wrow[w] = row;
}
/* #######################################################################
 * void ts_copy_bg (void) / ts_touch (int w) / ts_update (int w)
 * purpose:
 *     The curses-quirk hooks: ts_copy_bg stays a no-op (the
 *     prompt paints cells the reveal restores - exactly the
 *     curses timing); ts_touch/the_reveal ARE the contract (see
 *     the state block); ts_update/refresh draw the cursor at
 *     the tracked position (the flicker-round contract).
 *     Drawing is immediate on the SMART_REFRESH window - no
 *     deferred batch exists.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_copy_bg (void)
{
}
/* #######################################################################
 * static void the_blit (void)
 * purpose:
 *     The ONE physical update: copy the backing bitmap to the
 *     window - the doupdate half of the wnoutrefresh/doupdate
 *     contract. One blitter copy per flush (~20K on a stock
 *     A500, sub-frame).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * ####################################################################### */
/* #######################################################################
 * static void the_touch_rows (int y1, int y2)
 * purpose:
 *     Record the pixel rows a drawing op touched - the blit's
 *     dirty band (a keystroke touches 1-3 rows, ~20x less than
 *     the full window).
 * returns:
 *     Nothing.
 * parameters:
 *     int y1, int y2: the pixel row range (inclusive).
 * ####################################################################### */
static void the_touch_rows (int y1, int y2)
{
	if (y1 < blit_y1)
	{
		blit_y1 = y1;
	}
	if (y2 > blit_y2)
	{
		blit_y2 = y2;
	}
}
/* #######################################################################
 * static void the_blit (void)
 * purpose:
 *     The ONE physical update: copy the backing bitmap's touched
 *     band to the window - the doupdate half of the contract.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     THE COALESCING RULE (the type-ahead fix): a key waiting in
 *     the port means the next cycle's paints overwrite whatever
 *     this blit would show - SKIP it, and the repeat-storm
 *     backlog drains at paint speed with no wasted blits. The
 *     natural hook lands exactly: the blocking read happens
 *     when the queue is empty, and its blit then fires with the
 *     final state - a held-key storm resolves as ONE visual
 *     step. The window's IDCMP carries RAWKEY only, so a
 *     pending message IS a key.
 *     The band accumulates across skipped blits, so the eventual
 *     copy covers everything touched since the last real one.
 * ####################################################################### */
static void the_blit (int sync)
{
	run_flush ();			/* the pending run draws first */
	if (!term_ok || obm == NULL)
	{
		return;
	}
	if (fifo_n > 0)
	{
		if (!sync)
		{
			return;		/* a burst in progress: coalesce */
		}
		WaitTOF ();		/* the beam-synced progress: at most
					 * one blit per frame, the newest
					 * state each time - the burst
					 * shows smoothly, no tearing */
	}
	if (blit_y1 > blit_y2)
	{
		return;			/* nothing changed */
	}
	BltBitMapRastPort (obm, 0, (long) blit_y1, rp, 0,
		(long) blit_y1, (long) the_window->Width,
		(long) (blit_y2 - blit_y1 + 1), 0xC0);
	blit_y1 = 0x7FFFFFFF;		/* the band is spent */
	blit_y2 = -1;
}
/* #######################################################################
 * void ts_touch (int w) / static void the_reveal (int skip)
 * purpose:
 *     The curses touched-window contract, in shadow form: the
 *     core's prompt() ends with ts_touch(TS_WIN_EDIT) - mark the
 *     window's cells dirty; the reveal repaints the region from
 *     the cell shadow at the next ts_update of any OTHER window
 *     (VMS's rule - never the prompt itself, or a live prompt
 *     would vanish mid-echo; prompt_st's exit calls status_line()
 *     whose status update fires it at exactly the right moment).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the window to mark (ts_touch).
 *     int skip: (the_reveal) a window never repainted (the live
 *     prompt's own row).
 * notes:
 *     The repaint draws the shadow's attribute RUNS directly
 *     (not through paint(): the reveal must not disturb the
 *     tracked window cursors) - the block highlight, the bold
 *     [EOF] marker and the underlined control characters all
 *     restore faithfully. Idempotent by construction: the
 *     shadow already holds what it repaints. The cursor_covered
 *     reports make the reveal consume any cursor block it covers.
 * ####################################################################### */
void ts_touch (int w)
{
	if (w >= 0 && w < TS_WIN_COUNT)
	{
		dirty[w] = 1;
	}
}
static void the_reveal (int skip)
{
	char	buf[128];		/* one attr run; TS_COLS is 80 */
	int	w;
	int	row;
	int	c1;
	int	len;
	int	i;
	unsigned attr;

	run_flush ();			/* the reveal draws fresh runs */
	if (!term_ok)
	{
		return;
	}
	for (w = 0; w < TS_WIN_COUNT; w++)
	{
		if (w == skip || !dirty[w] || shadow_c[w] == NULL)
		{
			continue;
		}
		dirty[w] = 0;
		for (row = 0; row < wrows[w]; row++)
		{
			c1 = 0;
			while (c1 < TS_COLS)
			{
				attr = shadow_a[w][row * TS_COLS + c1];
				len = 0;
				while (c1 + len < TS_COLS &&
				       shadow_a[w][row * TS_COLS + c1 + len]
					== attr)
				{
					buf[len] =
					  shadow_c[w][row * TS_COLS + c1
						+ len];
					len++;
				}
				cursor_covered (w, row, c1, c1 + len);
				the_style (attr);
				the_touch_rows (
					(rorg[w] + row) * the_font->tf_YSize,
					(rorg[w] + row) * the_font->tf_YSize
					+ the_font->tf_YSize - 1);
				Move (&orp,
				      (long) (c1 * the_font->tf_XSize),
				      (long) ((rorg[w] + row)
					* the_font->tf_YSize
					+ the_font->tf_Baseline));
				Text (&orp, buf, (long) len);
				c1 += len;
			}
		}
	}
}
void ts_update (int w)
{
	if (w != TS_WIN_PROMPT)
	{
		the_reveal (TS_WIN_PROMPT);
	}
}
/* #######################################################################
 * void ts_flush (void) / ts_refresh (int w)
 * purpose:
 *     The physical update point: everything is already on the
 *     SMART_REFRESH window, so the flush draws the cursor at the
 *     edit position (the only deferred object).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * ####################################################################### */
void ts_flush (void)
{
	the_reveal (TS_WIN_PROMPT);		/* the belt: display()'s
						 * ts_update(EDIT) already
						 * fired it */
	draw_cursor ();
	the_blit (0);				/* the ONE physical update
						 * (coalesced in a burst) */
}
void ts_refresh (int w)
{
	/* The CONTEXT CLASSIFIER (see the state block): the parked
	 * read's escape rule is decided from the last refresh. */
	if (w == TS_WIN_PROMPT)
	{
		the_context = CTX_PROMPT;
	}
	else if (w == TS_WIN_EDIT)
	{
		the_context = CTX_HELP;
	}
	/* The leaveok contract: only the editing surfaces place the
	 * cursor - the status and ruler windows' refreshes NEVER draw
	 * a block (their tracked painters skip unchanged cells, so a
	 * block there would sit stale forever - the inverted file
	 * name's first character). */
	if (w == TS_WIN_EDIT || w == TS_WIN_PROMPT)
	{
		draw_cursor ();
	}
	the_blit (0);
}
/* #######################################################################
 * void ts_scroll_ok (int w, int on) / ts_delete_line (int w) /
 *     ts_insert_line (int w)
 * purpose:
 *     The hardware line-shift hooks - REAL on the Amiga (the
 *     dscrlup/dscrldn/dtoeos/dinsln core cases take the AMIGA
 *     branches): ScrollRaster shifts the offscreen's edit region
 *     by one row (the blitter, ~1-2ms - the microemacs scroll
 *     architecture: shift + paint only the exposed row, instead
 *     of the 22-row repaint), the cell shadow shifts with it
 *     (the reveal stays exact), the drawn cursor block's
 *     bookkeeping follows the shift (its pixels moved with the
 *     content - an undraw at the old cell would be a ghost),
 *     and the whole region joins the dirty band.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window (only the edit region shifts).
 *     int on: (scroll_ok) recorded; the shift is always safe on
 *     the backend's own offscreen.
 * notes:
 *     ScrollRaster leaves the VACATED row undefined - the core
 *     paints it (the exposed-row disp_page in the cases). The
 *     shift direction: insert = the content moves DOWN (a blank
 *     row at the cursor's row), delete = the content moves UP.
 * ####################################################################### */
void ts_scroll_ok (int w, int on)
{
}
void ts_delete_line (int w)
{
	int	r;
	int	top;

	if (!term_ok || w != TS_WIN_EDIT)
	{
		return;
	}
	run_flush ();
	top = wrow[w];				/* the shift's reference row */
	/* THE SIGN: positive DY moves the content UP (the argument is
	 * the view's pan, not the content's travel - the round-eleven
	 * inversion, caught by the hardware's "line 1 drifting down"
	 * signature); the rectangle STARTS at the reference row: the
	 * mid-screen dtoeos/dinsln shifts must not move the rows
	 * above the cursor. */
	ScrollRaster (&orp, 0, (long) the_font->tf_YSize,
		0, (long) ((rorg[w] + top) * the_font->tf_YSize),
		(long) the_window->Width - 1,
		(long) ((rorg[w] + wrows[w]) * the_font->tf_YSize) - 1);
	for (r = top; r < wrows[w] - 1; r++)	/* the shadow shifts up */
	{
		memcpy (shadow_c[w] + r * TS_COLS,
			shadow_c[w] + (r + 1) * TS_COLS, (size_t) TS_COLS);
		memcpy (shadow_a[w] + r * TS_COLS,
			shadow_a[w] + (r + 1) * TS_COLS,
			(size_t) TS_COLS * sizeof (unsigned));
	}
	memset (shadow_c[w] + (wrows[w] - 1) * TS_COLS, ' ',
		(size_t) TS_COLS);
	memset (shadow_a[w] + (wrows[w] - 1) * TS_COLS, 0,
		(size_t) TS_COLS * sizeof (unsigned));
	if (drawn && dwin == w && drow >= top)
	{
		drow--;				/* the block moved with the
						 * content */
		if (drow < top)
		{
			drawn = 0;		/* it scrolled out: consumed */
		}
	}
	the_touch_rows (rorg[w] * the_font->tf_YSize,
		(rorg[w] + wrows[w]) * the_font->tf_YSize - 1);
}
void ts_insert_line (int w)
{
	int	r;
	int	top;

	if (!term_ok || w != TS_WIN_EDIT)
	{
		return;
	}
	run_flush ();
	top = wrow[w];
	for (r = wrows[w] - 1; r > top; r--)	/* the shadow shifts down */
	{
		memcpy (shadow_c[w] + r * TS_COLS,
			shadow_c[w] + (r - 1) * TS_COLS, (size_t) TS_COLS);
		memcpy (shadow_a[w] + r * TS_COLS,
			shadow_a[w] + (r - 1) * TS_COLS,
			(size_t) TS_COLS * sizeof (unsigned));
	}
	memset (shadow_c[w] + top * TS_COLS, ' ', (size_t) TS_COLS);
	memset (shadow_a[w] + top * TS_COLS, 0,
		(size_t) TS_COLS * sizeof (unsigned));
	/* THE SIGN: negative DY moves the content DOWN (see the note
	 * in ts_delete_line); the rectangle starts at the reference
	 * row. */
	ScrollRaster (&orp, 0, -(long) the_font->tf_YSize,
		0, (long) ((rorg[w] + top) * the_font->tf_YSize),
		(long) the_window->Width - 1,
		(long) ((rorg[w] + wrows[w]) * the_font->tf_YSize) - 1);
	if (drawn && dwin == w && drow >= top)
	{
		drow++;				/* the block moved with the
						 * content */
		if (drow >= wrows[w])
		{
			drawn = 0;		/* it scrolled out */
		}
	}
	the_touch_rows (rorg[w] * the_font->tf_YSize,
		(rorg[w] + wrows[w]) * the_font->tf_YSize - 1);
}
/* #######################################################################
 * static int the_read (int block)
 * purpose:
 *     The input pump: one translated key, or -1 when nothing
 *     waits. The fixed raw codes above 0x40 map straight to
 *     TS_KEY_* (the documented-stable keys - cursor, backspace,
 *     return, escape, delete, help); everything else goes through
 *     MapRawKey() for the keymap's ANSI bytes.
 * returns:
 *     The key (a character or a TS_KEY_*), or -1 (block == 0 and
 *     nothing waits).
 * parameters:
 *     int block: 1 = wait for a message, 0 = poll.
 * notes:
 *     Key-up messages (IECODE_UP_PREFIX) are replied and
 *     skipped. Shift+cursor maps to the TS_KEY_SR/SF/SLEFT/SRIGHT
 *     set - the Amiga CAN deliver them, unlike ULTRIX.
 *     The mapped[] leftover serves multi-byte MapRawKey results
 *     one byte per read; the pushed[] LIFO serves ts_unread_key.
 * ####################################################################### */
/* #######################################################################
 * static void fifo_push (int k)
 * purpose:
 *     Queue one translated key. A full ring drops the key (the
 *     queue is 32 deep - far past any human burst; the drop is
 *     the safe side: a too-long held key keeps repeating).
 * returns:
 *     Nothing.
 * parameters:
 *     int k: the key.
 * ####################################################################### */
static void fifo_push (int k)
{
	if (fifo_n >= (int) (sizeof (fifo) / sizeof (fifo[0])))
	{
		return;
	}
	fifo[(fifo_head + fifo_n)
		% (int) (sizeof (fifo) / sizeof (fifo[0]))] = k;
	fifo_n++;
}
/* #######################################################################
 * static void the_pump (int block)
 * purpose:
 *     Drain the IDCMP port into the key FIFO: key-ups replied and
 *     discarded (noise - the coalescing check counts REAL keys
 *     only), key-downs translated, REFRESHWINDOW repaired (the
 *     blit of the current offscreen state - the re-exposure
 *     answer). Waits for the port's signal when block and the
 *     FIFO is empty.
 * returns:
 *     Nothing.
 * parameters:
 *     int block: 1 = wait for the port when the FIFO is empty,
 *     0 = poll.
 * notes:
 *     The pump stops at the FIFO's capacity; the port keeps the
 *     rest and the next read re-pumps.
 * ####################################################################### */
static void the_pump (int block)
{
	struct IntuiMessage *im;
	struct InputEvent ie;
	ULONG qual;
	UWORD code;

	for (;;)
	{
		while ((im = (struct IntuiMessage *)
			GetMsg (the_window->UserPort)) != NULL)
		{
			if (im->Class == IDCMP_REFRESHWINDOW)
			{
				/* The re-exposure repair: the window
				 * carries no restore buffer (SIMPLE_
				 * REFRESH) - the imagery comes from
				 * the backing bitmap. */
				ReplyMsg ((struct Message *) im);
				blit_y1 = 0;
				blit_y2 = the_window->Height - 1;
				the_blit (0);
				continue;
			}
			if (im->Class == IDCMP_MENUPICK)
			{
				/* The menu injection: the picked item
				 * queues its key sequence - the core
				 * processes them exactly as if typed
				 * (the macro recorder included). The
				 * ESCAPE PREFIX: ^U first when the core
				 * is parked in a prompt (aborts it) or
				 * a help (any key dismisses) - NEVER in
				 * MAIN, where ^U is the Unerase command
				 * (a phantom undo on every pick would
				 * be a silent data change). */
				UWORD mcode = im->Code;
				int mn = MENUNUM (mcode);
				int ni = ITEMNUM (mcode);
				int j;

				ReplyMsg ((struct Message *) im);
				if (mn < MENU_COUNT && ni < ITEM_MAX
					&& menu_items[mn][ni].label != NULL)
				{
					/* The About FIRST: its sentinel
					 * (-2) must not fall into the
					 * inject fence below (the round-
					 * fifteen nkeys>0 guard excluded
					 * it - the About died). */
					if (menu_items[mn][ni].nkeys
						== MENU_ABOUT)
					{
						the_about ();	/* the native
								 * requester: no
								 * keys, no escape */
						continue;
					}
					/* The inject path, fenced: only
					 * real key sequences (the
					 * separator's -1 never reaches
					 * here - a disabled item is
					 * unpickable - but the fence
					 * stays defensive). */
					if (menu_items[mn][ni].nkeys > 0)
					{
						if (the_context != CTX_MAIN)
						{
							fifo_push (0x15);
						}
						for (j = 0;
						     j < menu_items[mn][ni].nkeys;
						     j++)
						{
							fifo_push (
							  menu_items[mn][ni].keys[j]);
						}
					}
				}
				continue;
			}
			if (im->Class != IDCMP_RAWKEY
				|| (im->Code & IECODE_UP_PREFIX))
			{
				ReplyMsg ((struct Message *) im);
				continue;
			}
			code = im->Code;
			qual = im->Qualifier;
			ie.ie_NextEvent = NULL;
			ie.ie_Class = IECLASS_RAWKEY;
			ie.ie_SubClass = 0;
			ie.ie_Code = code;
			ie.ie_Qualifier = qual;
			ie.ie_EventAddress = *(APTR *) im->IAddress;
			ReplyMsg ((struct Message *) im);
			the_translate (code, qual, &ie);
			if (fifo_n >= (int) (sizeof (fifo)
				/ sizeof (fifo[0])))
			{
				return;		/* the queue is full: the
						 * port keeps the rest */
			}
		}
		if (fifo_n > 0 || !block)
		{
			return;
		}
		Wait (1L << the_window->UserPort->mp_SigBit);
	}
}
/* #######################################################################
 * static void the_translate (UWORD code, ULONG qual, struct InputEvent *ie)
 * purpose:
 *     One raw key event to key(s) in the FIFO: the documented-
 *     stable fixed codes first (cursor, backspace, return, escape,
 *     delete, tab, help - shift+cursor maps to the TS_KEY_SR/SF/
 *     SLEFT/SRIGHT set, which the Amiga CAN deliver), everything
 *     else through MapRawKey (a dead-key or Alt combo can map to
 *     several bytes: all of them queue).
 * returns:
 *     Nothing.
 * parameters:
 *     UWORD code: the raw key code.
 *     ULONG qual: the qualifier bits.
 *     struct InputEvent *ie: the event for MapRawKey.
 * ####################################################################### */
static void the_translate (UWORD code, ULONG qual, struct InputEvent *ie)
{
	static char buf[8];
	WORD n;
	int k;
	int i;

	k = 0;
	switch (code)
	{
	case 0x4C:				/* Cursor up */
		k = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT))
			? TS_KEY_SR : TS_KEY_UP;
		break;
	case 0x4D:				/* Cursor down */
		k = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT))
			? TS_KEY_SF : TS_KEY_DOWN;
		break;
	case 0x4F:				/* Cursor left */
		k = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT))
			? TS_KEY_SLEFT : TS_KEY_LEFT;
		break;
	case 0x4E:				/* Cursor right */
		k = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT))
			? TS_KEY_SRIGHT : TS_KEY_RIGHT;
		break;
	case 0x41:				/* Backspace */
		k = TS_KEY_BACKSPACE;
		break;
	case 0x44:				/* Return */
	case 0x43:				/* Enter (numeric) */
		k = TS_KEY_ENTER;
		break;
	case 0x45:				/* Escape */
		k = ESC;
		break;
	case 0x46:				/* Del / Remove */
		k = TS_KEY_DC;
		break;
	case 0x42:				/* Tab */
		k = '\t';
		break;
	case 0x59:				/* Help */
		k = TS_KEY_HELP;
		break;
	}
	if (k != 0)
	{
		fifo_push (k);
		return;
	}
	n = MapRawKey (ie, buf, (WORD) sizeof (buf), NULL);
	for (i = 0; i < n; i++)
	{
		fifo_push ((int) (unsigned char) buf[i]);
	}
	/* n <= 0: an unmappable key (a qualifier combo with no
	 * string) - nothing queues */
}
/* #######################################################################
 * int ts_read_key (int w) / ts_peek_key (void) / ts_unread_key (int k)
 * purpose:
 *     The input surface: blocking read, non-blocking peek, the
 *     pushback. The pushback is served first (the ULTRIX/VMS
 *     pattern), then any MapRawKey leftover, then the pump.
 * returns:
 *     The key, or -1 (peek: nothing waiting).
 * parameters:
 *     int w: the ts_win window (unused: one message port).
 *     int k: the pushed-back key.
 * notes:
 *     The peek CONSUMES: macro_drain's drain loop requires it
 *     (the io_vms contract).
 * ####################################################################### */
int ts_read_key (int w)
{
	int	k;

	if (!term_ok)
	{
		return (-1);
	}
	if (npush > 0)
	{
		return (pushed[--npush]);	/* the state didn't change */
	}
	the_pump (1);
	if (fifo_n == 0)
	{
		return (-1);
	}
	k = fifo[fifo_head];
	fifo_head = (fifo_head + 1)
		% (int) (sizeof (fifo) / sizeof (fifo[0]));
	fifo_n--;
	the_blit (1);			/* the catch-up AT the serve: the
					 * queue reflects the true
					 * remainder - beam-synced when a
					 * backlog continues (the burst
					 * shows per-frame progress), the
					 * queue-empty read fires with the
					 * final state */
	return (k);
}
int ts_peek_key (void)
{
	int	k;

	if (!term_ok)
	{
		return (-1);
	}
	if (npush > 0)
	{
		return (pushed[npush - 1]);
	}
	the_pump (0);			/* the poll fills the FIFO */
	if (fifo_n == 0)
	{
		return (-1);
	}
	/* The peek CONSUMES (the io_vms/curses contract: macro_drain's
	 * drain loop requires it; key_scan re-pushes what it keeps). */
	k = fifo[fifo_head];
	fifo_head = (fifo_head + 1)
		% (int) (sizeof (fifo) / sizeof (fifo[0]));
	fifo_n--;
	return (k);
}
void ts_unread_key (int k)
{
	if (npush < (int) (sizeof (pushed) / sizeof (pushed[0])))
	{
		pushed[npush++] = k;
	}
}
/* #######################################################################
 * void ts_beep (void) / void ts_cursor_visible (int on) /
 *     char * ts_term_name (void)
 * purpose:
 *     The bell (DisplayBeep: the Amiga's visible flash - not all
 *     machines have speakers), the cursor visibility flag, and
 *     the info screen's terminal name.
 * returns:
 *     ts_term_name: a static string (do not free).
 * parameters:
 *     int on: 1 = visible, 0 = hidden.
 * ####################################################################### */
void ts_beep (void)
{
	if (term_ok)
	{
		DisplayBeep (the_screen);
	}
}
void ts_cursor_visible (int on)
{
	if (!term_ok)
	{
		curvis = on;
		return;
	}
	if (on)
	{
		curvis = 1;
		the_context = CTX_MAIN;		/* display()'s tail: the
						 * parked read is the main
						 * loop (the classifier) */
		draw_cursor ();			/* materialize (the display
						 * cycle ends HERE - the
						 * flush ran while the flag
						 * was still clear, exactly
						 * the curses timing) */
		the_blit (0);			/* and out - the cycle's
						 * physical update */
	}
	else
	{
		curvis = 0;
		if (drawn)
		{
			if (painted_over)
			{
				painted_over = 0;	/* the paint ate it */
			}
			else
			{
				the_block (dwin, drow, dcol);	/* undraw */
			}
			drawn = 0;
		}
	}
}
char * ts_term_name (void)
{
	return ("AmigaOS Intuition (custom screen, topaz 8)");
}

#endif /* AMIGA */
