/* #######################################################################
 * amigaprobe.c - TextStar's Amiga instrument.
 * purpose:
 *     Verify the environment the io_amiga.c backend depends on,
 *     with nothing of TextStar in between: the custom screen and
 *     the borderless window at the backend's exact geometry, the
 *     V36 soft styles (bold = the overprint, underline under the
 *     baseline), the pen-swap reverse, the RectFill clear, the
 *     COMPLEMENT cell cursor, DisplayBeep - each step visible on
 *     the screen, then a control-key sweep printing every key's
 *     RAW code + qualifier + MapRawKey bytes AS PRESSED. The
 *     durable summary prints on the launching console at the end.
 * notes:
 *     The build (cross, on the UNIX host):
 *         make -f Makefile.amiga probe
 *     THE CHECKLIST this run answers:
 *     - PAL (640x256 = 80x32) or NTSC (80x25): the geometry line
 *     - the topaz soft styles render (bold/underline rows)
 *     - Ctrl+letter maps to 0x01-0x1A (the WordStar control set)
 *     - the fixed keys (cursor/backspace/return/esc/del/tab/help)
 *       report their raw codes
 *     - DisplayBeep flashes
 *     - the stack is enough for the sweep (the editor needs more)
 * ####################################################################### */

#include <stdio.h>
#include <string.h>
#include <exec/types.h>
#include <exec/ports.h>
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

#define PROBE_KEYS	32
#define PER_ROW		4

extern struct DosLibrary *DOSBase;	/* the vbcc startup defines it */
static struct IntuitionBase *IntuitionBase;
static struct GfxBase *GfxBase;
static struct Library *KeymapBase;
extern struct ExecBase *SysBase;	/* the vbcc startup defines it */
static struct Screen *scr;
static struct Window *win;
static struct RastPort *rp;
static struct TextFont *font;
static struct TextAttr topaz = { "topaz.font", 8, FS_NORMAL, FPF_ROMFONT };

static int
cell_x (int col)
{
	return (col * font->tf_XSize);
}
static int
cell_y (int row)
{
	return (row * font->tf_YSize + font->tf_Baseline);
}
/* One report line at a cell row. */
static void
probe_line (int row, char *s)
{
	Move (rp, (long) cell_x (0), (long) cell_y (row));
	Text (rp, s, (long) strlen (s));
}
/* The styles: plain, bold, underlined, pen-swap reverse. */
static void
probe_style (int mode)
{
	ULONG st = 0;

	switch (mode)
	{
	case 1:
		st = FSF_BOLD;
		break;
	case 2:
		st = FSF_UNDERLINED;
		break;
	}
	SetSoftStyle (rp, st, AskSoftStyle (rp));
	if (mode == 3)
	{
		SetAPen (rp, 0);
		SetBPen (rp, 1);
	}
	else
	{
		SetAPen (rp, 1);
		SetBPen (rp, 0);
	}
	SetDrMd (rp, JAM2);
}
/* One blocking key: the sweep's pause. */
static int
probe_key (void)
{
	struct IntuiMessage *im;
	struct InputEvent ie;
	static char buf[8];
	WORD n;

	for (;;)
	{
		Wait (1L << win->UserPort->mp_SigBit);
		while ((im = (struct IntuiMessage *)
			GetMsg (win->UserPort)) != NULL)
		{
			if (im->Class == IDCMP_RAWKEY &&
			    !(im->Code & IECODE_UP_PREFIX))
			{
				ie.ie_NextEvent = NULL;
				ie.ie_Class = IECLASS_RAWKEY;
				ie.ie_SubClass = 0;
				ie.ie_Code = im->Code;
				ie.ie_Qualifier = im->Qualifier;
				ie.ie_EventAddress = *(APTR *) im->IAddress;
				n = MapRawKey (&ie, buf, (WORD) sizeof (buf), NULL);
				ReplyMsg ((struct Message *) im);
				if (n > 0)
				{
					return ((int) (unsigned char) buf[0]);
				}
				return (-1);		/* unmappable: report it */
			}
			ReplyMsg ((struct Message *) im);
		}
	}
}
int
main (int argc, char **argv)
{
	static struct NewScreen ns;
	static struct NewWindow nw;
	ULONG softmask;
	int pal;
	int cols;
	int rows;
	int i;
	int row;
	int col;
	int n;
	int code;
	int qual;
	int mapped;
	int failed;


	IntuitionBase = (struct IntuitionBase *)
		OpenLibrary ((STRPTR) "intuition.library", 36L);
	GfxBase = (struct GfxBase *)
		OpenLibrary ((STRPTR) "graphics.library", 36L);
	KeymapBase = OpenLibrary ((STRPTR) "keymap.library", 36L);
	/* dos.library: the vbcc startup already opened it (DOSBase is
	 * the C library's own); nothing to open, nothing to close. */
	if (IntuitionBase == NULL || GfxBase == NULL ||
	    KeymapBase == NULL)
	{
		Printf ("probe: a library failed to open\n");
		return (20);
	}

	ns.LeftEdge = 0;
	ns.TopEdge = 0;
	ns.Width = 640;
	ns.Height = 256;			/* PAL first */
	ns.Depth = 1;
	ns.DetailPen = 0;
	ns.BlockPen = 1;
	ns.ViewModes = HIRES;
	ns.Type = CUSTOMSCREEN;		/* the drag bar renders */
	ns.Font = &topaz;
	ns.DefaultTitle = (UBYTE *) "TextStar probe";
	ns.Gadgets = NULL;
	ns.CustomBitMap = NULL;
	scr = OpenScreen (&ns);
	pal = (scr != NULL);
	if (scr == NULL)
	{
		ns.Height = 200;			/* NTSC */
		scr = OpenScreen (&ns);
	}
	if (scr == NULL)
	{
		Printf ("probe: OpenScreen failed\n");
		return (20);
	}

	nw.LeftEdge = 0;
	nw.TopEdge = scr->BarHeight + 1;	/* below the drag bar */
	nw.Width = scr->Width;
	nw.Height = scr->Height - (scr->BarHeight + 1);
	nw.DetailPen = -1;
	nw.BlockPen = -1;
	nw.IDCMPFlags = IDCMP_RAWKEY;
	nw.Flags = BORDERLESS | SMART_REFRESH | NOCAREREFRESH
		| ACTIVATE | RMBTRAP;	/* no BACKDROP: the bar stays */
	nw.FirstGadget = NULL;
	nw.CheckMark = NULL;
	nw.Title = (UBYTE *) NULL;
	nw.Screen = scr;
	nw.BitMap = NULL;
	nw.MinWidth = 100;
	nw.MinHeight = 45;
	nw.MaxWidth = scr->Width;
	nw.MaxHeight = scr->Height - (scr->BarHeight + 1);
	nw.Type = CUSTOMSCREEN;
	win = OpenWindow (&nw);
	if (win == NULL)
	{
		CloseScreen (scr);
		Printf ("probe: OpenWindow failed\n");
		return (20);
	}
	rp = win->RPort;
	font = OpenFont (&topaz);
	SetFont (rp, font);
	softmask = AskSoftStyle (rp);
	cols = win->Width / font->tf_XSize;
	rows = win->Height / font->tf_YSize;

	RectFill (rp, 0, 0, (long) win->Width - 1, (long) win->Height - 1);
	probe_style (0);
	probe_line (0, "TextStar Amiga probe - the geometry:");
	probe_line (1, "the screen with its DRAG BAR, window below it");
	probe_line (3, "PLAIN TEXT (pen 1 on pen 0, JAM2)");
	probe_style (1);
	probe_line (4, "FSF_BOLD - the overprint soft style");
	probe_style (2);
	probe_line (5, "FSF_UNDERLINED - under the baseline");
	probe_style (3);
	probe_line (6, "PEN SWAP - the reverse rendition");
	probe_style (0);
	probe_line (8, "ClearEOL next: the tail of this line dies");
	probe_line (9, "RectFill erase next: this whole row dies");
	probe_line (11, "the COMPLEMENT cursor cell at the next cell");
	probe_line (13, "DisplayBeep next: the screen flashes");
	probe_line (15, "then the key sweep: 32 keys, raw+qual+mapped");
	probe_line (17, "press any key for step 1 (the ClearEOL)");
	probe_key ();

	/* Step 1: ClearEOL from the middle of row 8. */
	probe_style (0);
	Move (rp, (long) cell_x (24), (long) cell_y (8));
	ClearEOL (rp);
	probe_line (17, "step 1 done: row 8's tail? - key: RectFill");
	probe_key ();

	/* Step 2: RectFill row 9 away (pen 0, JAM1). */
	SetAPen (rp, 0);
	SetDrMd (rp, JAM1);
	RectFill (rp, 0, (long) (9 * font->tf_YSize),
		(long) win->Width - 1,
		(long) (10 * font->tf_YSize) - 1);
	SetDrMd (rp, JAM2);
	probe_line (17, "step 2 done: row 9 blank? - key: cursor");
	probe_key ();

	/* Step 3: the complement cursor cell at (11, 4). */
	SetDrMd (rp, COMPLEMENT);
	RectFill (rp, (long) cell_x (4), (long) (11 * font->tf_YSize),
		(long) cell_x (5) - 1, (long) (12 * font->tf_YSize) - 1);
	SetDrMd (rp, JAM2);
	probe_line (17, "step 3 done: the block cursor? - key: beep");
	probe_key ();

	/* Step 4: the visible bell. */
	DisplayBeep (scr);
	probe_line (17, "step 4 done: the flash? - key: the sweep");
	probe_key ();

	/* The sweep: 32 keys, raw code + qualifier + mapped bytes. */
	RectFill (rp, 0, (long) (18 * font->tf_YSize),
		(long) win->Width - 1, (long) win->Height - 1);
	probe_line (18, "the sweep: 32 keys (raw qual -> mapped bytes)");
	row = 19;
	col = 0;
	failed = 0;
	for (i = 0; i < PROBE_KEYS; i++)
	{
		char	buf[8];
		char	line[64];
		struct InputEvent ie;
		struct IntuiMessage *im;

		while ((im = (struct IntuiMessage *)
			GetMsg (win->UserPort)) == NULL)
		{
			Wait (1L << win->UserPort->mp_SigBit);
		}
		code = -1;
		qual = 0;
		mapped = 0;
		buf[0] = 0;
		if (im->Class == IDCMP_RAWKEY && !(im->Code & IECODE_UP_PREFIX))
		{
			code = im->Code;
			qual = im->Qualifier;
			ie.ie_NextEvent = NULL;
			ie.ie_Class = IECLASS_RAWKEY;
			ie.ie_SubClass = 0;
			ie.ie_Code = im->Code;
			ie.ie_Qualifier = im->Qualifier;
			ie.ie_EventAddress = *(APTR *) im->IAddress;
			n = MapRawKey (&ie, buf, (WORD) sizeof (buf), NULL);
			if (n > 0)
			{
				mapped = (int) (unsigned char) buf[0];
			}
			else
			{
				mapped = -1;
				failed++;
			}
		}
		ReplyMsg ((struct Message *) im);
		if (code >= 0)
		{
			sprintf (line, "%02x/%04x->%02x  ", code, qual, mapped);
		}
		else
		{
			sprintf (line, "up        ");
		}
		probe_style (0);
		Move (rp, (long) cell_x (col * 20), (long) cell_y (row));
		Text (rp, line, (long) strlen (line));
		col++;
		if (col >= PER_ROW)
		{
			col = 0;
			row++;
			if (row >= rows)
			{
				row = 19;
			}
		}
	}

	/* The durable record, on the launching console. */
	Printf ("probe: %s geometry %ldx%ld cells, font %ldx%ld, softmask %08lx\n",
		(LONG) (pal ? "PAL" : "NTSC"),
		(LONG) cols, (LONG) rows,
		(LONG) font->tf_XSize, (LONG) font->tf_YSize, softmask);
	Printf ("probe: %ld unmappable keys in the sweep\n", (LONG) failed);
	Printf ("probe: done\n");

	CloseWindow (win);
	CloseScreen (scr);
	CloseFont (font);
	CloseLibrary (KeymapBase);
	CloseLibrary ((struct Library *) GfxBase);
	CloseLibrary ((struct Library *) IntuitionBase);
	return (0);
}
