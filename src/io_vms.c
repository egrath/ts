/* #######################################################################
 * io_vms.c - TextStar I/O backend: OpenVMS (SMG).
 * purpose:
 *     A curses-less backend implementing the terminal-independent ts_
 *     surface declared in ts.h on DEC's Screen Management facility
 *     (SMG$), the native terminal layer of OpenVMS: virtual displays
 *     with cell-diff updates built for VT terminals on serial lines,
 *     a virtual keyboard with decoded keypad input. Target: OpenVMS
 *     5.5-2 on VAX, built with DEC C (Compaq C) 6.4.
 * notes:
 *     OBJECTS AND WINDOWS. Each window has its own SMG virtual
 *     display: the status line, the tab ruler, the edit window -
 *     and a 1-row PROMPT overlay, SMG's native equivalent of the
 *     curses prompt window. The prompt display is PER-SESSION: it
 *     is created at the prompt's own column (the width running to
 *     the right edge, so the edit row's text shows around the
 *     message natively, with its own attributes) and pasted on top
 *     of the edit display's first row at the session open; the
 *     session ends at the first write to another window OR at the
 *     execution of the pending mark - prompt() leaves
 *     ts_touch(TS_WIN_EDIT) as the dismissal mark, and the next
 *     refresh/update of any non-prompt window tears the overlay
 *     down (the curses "the edit repaints over the prompt at the
 *     next flush" timing, mirrored). The end DELETES the display:
 *     SMG repaints the revealed span from the edit display's
 *     cells, which the prompt never touched, so prompt artifacts
 *     cannot survive a command. A chained message outside the
 *     overlay's span re-creates it at the new column (the ^K-
 *     hint's session survives the menu key's read; the abandon
 *     prompt lands left of it). The help slot stays uncreated
 *     (dead code upstream, same as the curses backend).
 *     The pasteboard, a separate virtual KEYBOARD and the displays
 *     are distinct SMG objects with distinct identifiers - the
 *     pasteboard id is never used as a keyboard id. Because a
 *     display has ONE cursor but a ts_win has its own, the backend
 *     tracks row/column and attribute state per window in static
 *     arrays and converts to SMG's 1-based coordinates at the write.
 *
 *     BATCHING. Rendering happens inside a pasteboard update batch:
 *     SMG$BEGIN_PASTEBOARD_UPDATE defers physical output,
 *     SMG$END_PASTEBOARD_UPDATE releases it. The batch is opened at
 *     initialization, every flush closes and re-opens it, and the
 *     keyboard read runs with batching disabled - the batch is ended
 *     before blocking for input and re-opened afterwards. The
 *     batch_active flag changes only after successful SMG calls, so
 *     a batch is never ended that was never started.
 *
 *     INPUT. SMG$READ_KEYSTROKE on the virtual keyboard returns the
 *     terminator code of the key struck (a 16-bit value: the SMG$K_
 *     TRM_* codes for function and editing keys, the character code
 *     for ordinary and control characters). The DEL key needs no
 *     escape-sequence peeking: SMG decodes the terminal. A lone ESC
 *     arrives as the literal 0x1B and opens the ^K-substitute menu
 *     exactly as on the other platforms. Ctrl+Z is SMG's EOF
 *     convention: the read returns SMG_EOF_COND (0x00128402,
 *     measured on the target - the message text is not installed
 *     on 5.5) and LATCHES the keyboard in the EOF state, so every
 *     later read fails too; kbd_eof recognizes the condition,
 *     deletes and re-creates the virtual keyboard (the recovery),
 *     and the read paths deliver the literal Ctrl+Z byte - the
 *     WordStar scroll command, with input intact after it. Any
 *     other failed read stays -1. ts_peek_key attempts a
 *     timed read with a zero-second timeout for the macro replay's
 *     type-ahead suppression; whether a zero timeout means "return
 *     immediately" on OpenVMS 5.5 is a hardware-verify item (the
 *     checklist below) - VMS_SMG_NO_TIMED_PEEK reverts ts_peek_key
 *     to the pushback stack only.
 *
 *     RAW INPUT MODE. The default VMS terminal driver intercepts
 *     several control characters before any program sees them
 *     (verified on the target): Ctrl+C interrupts, Ctrl+O toggles
 *     output suppression, Ctrl+Q/Ctrl+S are the XON/XOFF flow
 *     control, Ctrl+T prints process statistics, Ctrl+Y interrupts
 *     to DCL, and the driver's input filter mangled Ctrl+X (0x15
 *     instead of 0x18). TextStar's WordStar interface needs those
 *     keys, so initialization sets TT2$M_PASTHRU (the driver passes
 *     the control characters through), clears TT$M_TTSYNC (the
 *     driver's XON/XOFF flow control) and disables the CLI
 *     Ctrl+T/Ctrl+Y interceptors (LIB$DISABLE_CTRL) - the
 *     programmatic equivalent of SET TERMINAL/PASTHRU/NOTTSYNC and
 *     SET NOCONTROL=(T,Y), verified on the target. Consequences,
 *     both intentional: the terminal-side XON/XOFF output flow
 *     control is gone while TextStar runs (Ctrl+S and Ctrl+Q are
 *     editor commands), and Ctrl+Y no longer interrupts to DCL
 *     (there is no VMS signal handler behind it - the crash-save
 *     follow-up in the checklist matters more on this platform).
 *     The original characteristics and CLI mask are captured before
 *     SMG initialization touches the terminal and restored after
 *     SMG's teardown, so neither SMG's own changes nor its cleanup
 *     can lose them.
 *
 *     BUILD (DEC C 6.4, OpenVMS 5.5-2): $ MMS - DESCRIP.MMS at
 *     the tree root builds build_vms/ts.exe with CC/OPTIMIZE, and
 *     the probe on demand (see that file). The manual fallback (no
 *     MMS installed): $ CC IO_VMS and the core sources, then
 *         $ LINK TS,IO_VMS,BLOCKS,EDIT,MACRO,COMMAND,FILES,SEARCH,-
 *             DATA,HELP,DISPLAY,TS.OPT/OPTIONS
 *     with ts.opt (tree root, travels with the sources) containing
 *         SYS$LIBRARY:SMGSHR.EXE/SHARE
 *     A shareable image CANNOT sit in the LINK input list itself:
 *     the linker parses it as an object module there and rejects it
 *     with illegal-record errors - the options file is the only way.
 *     descrip.h, smgdef.h and ssdef.h ship with DEC C, and smgdef.h
 *     carries the SMG$K_TRM_* terminator codes; smgtrm.h does not
 *     exist on this install (hardware-verified). The runtime
 *     instrument for SMG trouble is tests/vmsprobe.c - every SMG
 *     step alone, condition values printed, nothing of TextStar in
 *     between.
 *
 *     REFERENCES. The signatures and semantics follow the OpenVMS
 *     Screen Management documentation (the maintainer's extracts
 *     from the OpenVMS 5.5 manual, in particular SMG$CREATE_
 *     PASTEBOARD with its output-device second argument), the
 *     OpenVMS I/O User's Reference Manual (the terminal
 *     IO$_SENSEMODE/IO$_SETMODE characteristics buffer), the LIB$
 *     manual (LIB$DISABLE_CTRL/LIB$ENABLE_CTRL), the target's
 *     smgdef.h; io_curses.c is the behavioral reference.
 *
 *     HARDWARE-VERIFY CHECKLIST. RESOLVED on hardware (the passes
 *     of 2026-12-11/12; each item's observation was made):
 *     - the terminator-code range: no SMG$K_TRM_ constant overlaps
 *       0x00-0xFF except SMG$K_TRM_DELETE (0x7F, deliberately the
 *       backward delete) - vmsprobe's trm_report printed the
 *       target's real table; the WordStar control keys can never
 *       be shadowed.
 *     - the raw-input configuration and its persistence through
 *       SMG's reads: PASTHRU/NOTTSYNC verified at the bit level,
 *       chk E, the full Ctrl sweep (0001-0019, Ctrl+X = 0018), the
 *       restoration MATCH.
 *     - the terminal characteristics buffer layout: three
 *       longwords, only 1 and 2 modified (the first raw-mode
 *       attempt modified longwords 0 and 1 - that is why the keys
 *       stayed eaten; the probe's read-back re-verifies it).
 *     - the overlay session end: SMG$UNPASTE_VIRTUAL_DISPLAY fails
 *       on this target (SMG-F condition 00128244, message text not
 *       installed, batched and unbatched alike) - the DELETE-based
 *       end is verified instead, the reveal included.
 *     - the Ctrl+Z EOF convention: SMG_EOF_COND (00128402)
 *       measured, the keyboard latching confirmed, the
 *       delete-and-recreate recovery verified.
 *     - LIB$DISABLE_CTRL/LIB$ENABLE_CTRL (mask by reference): the
 *       CLI Ctrl+T/Ctrl+Y interceptors stay off while TextStar
 *       runs and return afterwards.
 *     - physical cursor placement: the cursor sits in the text after
 *       every flush (implicit by use throughout the passes).
 *     STILL OPEN (the natural next hardware pass):
 *     - the peek's zero-second timeout: must return immediately
 *       with no key queued; if it blocks instead, compile with
 *       VMS_SMG_NO_TIMED_PEEK (ts_peek_key then reports only the
 *       pushback stack, and macro type-ahead suppression degrades
 *       to pass-boundary aborts - the documented upstream
 *       limitation). Observation: a macro replay with keys typed
 *       mid-replay - MACROS HAVE NOT BEEN EXERCISED ON VMS YET.
 *     - a lone ESC's delivery timing through SMG's decoder.
 *       Observation: ESC opens the ESC- menu without delay.
 *     - rendition exactness: put_chars writes with rendition-set
 *       only (complement absent); if written cells preserve stale
 *       attributes instead of taking exactly the requested
 *       rendition, the complement argument is the fix. Implicitly
 *       fine by use (bold [EOF], reverse ruler); not explicitly
 *       checked cell by cell.
 *     - SMG$K_TRM_DELETE's key identity: which physical key
 *       delivers 0x7F on this console. Implicitly fine by use.
 *     ####################################################################### */

#include "ts.h"

/* smgdef.h carries the video rendition flags AND the SMG$K_TRM_*
 * terminator codes on the target (DEC C 6.4, OpenVMS 5.5-2): there
 * is no smgtrm.h on that install (hardware-verified). ssdef.h
 * supplies SS$_NORMAL and SS$_BADPARAM. The raw-input mode adds the
 * terminal driver function codes and characteristics (iodef.h,
 * ttdef.h, tt2def.h); the CLI control-character mask bits come from
 * <libclidef.h> when the install provides it, otherwise from the
 * documented guarded values below. */
#include <descrip.h>
#include <smgdef.h>
#include <ssdef.h>
#include <iodef.h>
#include <ttdef.h>
#include <tt2def.h>

/* The CLI control-character mask bits for the raw-input mode:
 * <libclidef.h> is the official source when the install provides it
 * (define VMS_SMG_USE_LIBCLIDEF to include it); otherwise the values
 * below apply, verified against the OpenVMS RTL Library
 * documentation. The guards defer to any header that does define
 * the constants. */
#ifdef VMS_SMG_USE_LIBCLIDEF
#include <libclidef.h>
#endif
#ifndef LIB$M_CLI_CTRLT
# define LIB$M_CLI_CTRLT	0x00100000UL
#endif
#ifndef LIB$M_CLI_CTRLY
# define LIB$M_CLI_CTRLY	0x02000000UL
#endif

/* SMG's Ctrl+Z EOF condition - the value MEASURED by the probe on
 * the target (the sweep's failed read; the message text is not
 * installed on 5.5, so F$MESSAGE cannot name it - the numeric value
 * is the only handle). The documented convention: "under certain
 * conditions, a Ctrl/Z in the input stream terminates the current
 * read operation as well as the next read operation"; measured on
 * this target it is harsher - EVERY read after it fails with this
 * status until the virtual keyboard is re-created. The exact-value
 * comparison is deliberate: any other SMG failure stays a failed
 * read (-1). */
# define SMG_EOF_COND	0x00128402UL

/* This file ships its own prototypes for the SMG routines: accurate
 * local declarations with the documented argument lists - trailing
 * optional arguments are simply omitted from the call, and a literal
 * 0 argument entry supplies an omitted INTERMEDIATE argument (the
 * callee receives the supplied argument count, so undocumented
 * arguments are not passed). Identifiers, dimensions, coordinates
 * and condition values are unsigned long (32-bit longwords); the
 * keyboard terminator code is unsigned short (word); string
 * arguments take character descriptors. Prefer DEC C's own
 * <smg$routines.h> if the target installation provides it: define
 * VMS_SMG_USE_DEC_HEADERS and this block disappears. */
#ifndef VMS_SMG_USE_DEC_HEADERS
extern int smg$create_pasteboard (unsigned long *,
	struct dsc$descriptor_s *, unsigned long *, unsigned long *);
extern int smg$create_virtual_keyboard (unsigned long *);
extern int smg$create_virtual_display (unsigned long *,
	unsigned long *, unsigned long *);
extern int smg$paste_virtual_display (unsigned long *,
	unsigned long *, unsigned long *, unsigned long *);
extern int smg$delete_virtual_display (unsigned long *);
extern int smg$delete_pasteboard (unsigned long *);
extern int smg$delete_virtual_keyboard (unsigned long *);
extern int smg$put_chars (unsigned long *, struct dsc$descriptor_s *,
	unsigned long *, unsigned long *, unsigned long *,
	unsigned long *, unsigned long *, unsigned long *);
extern int smg$erase_display (unsigned long *);
extern int smg$set_cursor_abs (unsigned long *, unsigned long *,
	unsigned long *);
extern int smg$begin_pasteboard_update (unsigned long *);
extern int smg$end_pasteboard_update (unsigned long *);
extern int smg$read_keystroke (unsigned long *, unsigned short *,
	struct dsc$descriptor_s *, unsigned long *);
extern int smg$ring_bell (unsigned long *);
#endif

/* The raw-input mode's system services and LIB$ routines: local
 * declarations, the same pattern as the SMG block (the constants
 * come from the official headers above). LIB$DISABLE_CTRL and
 * LIB$ENABLE_CTRL take both arguments by reference (verified against
 * the OpenVMS RTL Library documentation). */
extern int sys$assign (struct dsc$descriptor_s *, unsigned short *,
	unsigned long, unsigned long *);
extern int sys$qiow (unsigned long, unsigned short, unsigned long,
	unsigned short *, void *, void *, void *, unsigned long,
	void *, void *, void *, void *);
extern int sys$dassgn (unsigned short);
extern int lib$disable_ctrl (unsigned long *, unsigned long *);
extern int lib$enable_ctrl (unsigned long *, unsigned long *);

static unsigned long dsp[TS_WIN_COUNT];	/* virtual display ids	*/
static int have[TS_WIN_COUNT];	/* the window is writable	*/
static int wrow[TS_WIN_COUNT];	/* tracked cursor, 0-based	*/
static int wcol[TS_WIN_COUNT];	/*   "      "      "       "	*/
static unsigned wattr[TS_WIN_COUNT];	/* attr state per window */
static int wox[TS_WIN_COUNT];	/* the window's paste column	*/
static int wwid[TS_WIN_COUNT];	/*   and its display's width	*/

static unsigned long pbid = 0;	/* the pasteboard id		*/
static unsigned long kbid = 0;	/* the virtual keyboard id	*/
static int pb_ok = 0;		/* the pasteboard was created	*/
static int kbd_ok = 0;		/* the keyboard was created	*/
static int batch_active = 0;	/* an update batch is open	*/
static int prompt_pasted = 0;	/* the prompt overlay is up	*/
static int prompt_pending = 0;	/* the edit must show again	*/

/* The raw-input mode state: the assigned terminal channel, the
 * original characteristics (captured before SMG initialization
 * touches the terminal), and the original CLI control mask - each
 * with its own ownership flag. */
static unsigned short tt_chan = 0;	/* the terminal I/O channel	*/
static int chan_ok = 0;		/* the channel was assigned	*/
static unsigned long tt_saved[3];	/* the original characteristics	*/
static int tt_saved_ok = 0;	/* they were retrieved		*/
static int tt_modified = 0;	/* they were changed for TextStar */
static unsigned long ctrl_saved = 0;	/* the original CLI ctrl mask	*/
static int ctrl_saved_ok = 0;	/* the mask was retrieved	*/
static int ctrl_disabled = 0;	/* the CLI handling was changed	*/

/* The pushback stack served by ts_read_key/ts_peek_key (the ULTRIX
 * ungetch shim's pattern, at the io layer). ts_peek_key CONSUMES -
 * key_scan's ESC probe and macro_drain's drain loop both rely on
 * that (they unread what they do not want). */
static int pstack[8];
static int pcount = 0;

int	TS_COLS = 80;			/* The terminal's width  */
int	TS_LINES = 24;			/*   and height          */

static unsigned long the_rend (unsigned attr);
static void the_fatal (char *what, unsigned long status);
static unsigned long terminal_save (void);
static unsigned long terminal_raw (void);
static void terminal_restore (void);
static void terminal_release (void);
static void batch_begin (void);
static void batch_end (void);
static void put_text (int w, char *s, int len, unsigned attr);
static void place_cursor (int w);
static unsigned long the_create (int w, int rows, int cols,
	int srow, int scol, int paste);
static int the_key (int k);
static int kbd_eof (unsigned long status);
static void prompt_teardown (void);
static void prompt_session (int w);

/* #######################################################################
 * static void prompt_teardown (void)
 * purpose:
 *     End the prompt overlay session: delete the overlay display
 *     (SMG repaints the revealed edit row natively) and clear the
 *     tracked state. Idempotent - nothing happens when no display
 *     is owned. The guard covers an owned-but-unpasted display (a
 *     failed paste) too: no orphan display survives a session.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The delete runs outside the update batch (batch_end first,
 *     batch_begin after) - the structural-operation pattern. The
 *     overlay's column offset (wox) dies with the display.
 * ####################################################################### */
static void prompt_teardown (void)
{
	if (prompt_pasted || have[TS_WIN_PROMPT])
	{
		batch_end ();
		smg$delete_virtual_display (&dsp[TS_WIN_PROMPT]);
		dsp[TS_WIN_PROMPT] = 0;
		have[TS_WIN_PROMPT] = 0;
		prompt_pasted = 0;
		wox[TS_WIN_PROMPT] = 0;
		batch_begin ();
	}
}
/* #######################################################################
 * static void prompt_session (int w)
 * purpose:
 *     Maintain the prompt overlay: a write to TS_WIN_PROMPT pastes
 *     the prompt display on top of the edit display's first row (if
 *     not already pasted), and a write to ANY OTHER window unpastes
 *     it - SMG then repaints the revealed edit row natively, because
 *     prompts never touch the edit display's cells. This is the SMG
 *     equivalent of the curses backend's ts_touch(TS_WIN_EDIT)
 *     after every prompt.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window being written.
 * notes:
 *     The session end DELETES the overlay instead of unpasting it:
 *     SMG$UNPASTE_VIRTUAL_DISPLAY fails on this target (an SMG-F
 *     condition, batched and unbatched alike - the message text is
 *     not installed), while the DELETE of a pasted display succeeded
 *     in every probe run. The next prompt session re-creates the
 *     display. The tracked state changes only after successful SMG
 *     calls.
 *
 *     The re-create branch is REACHABLE because put_text runs this
 *     before its own availability gate: the teardown zeroed
 *     have[TS_WIN_PROMPT] together with the delete, and the next
 *     session's first write re-creates the display on demand (the
 *     first wiring gated on have first, which made this branch dead
 *     code and killed the prompt window after one session - the
 *     startup "new file" warning consumed that session, so every
 *     prompt afterwards wrote nothing). The re-create is transparent
 *     to the writer: the_create resets the tracked cursor and
 *     attribute state, so the pending position is saved and
 *     restored around it.
 *
 *     The structural operations run OUTSIDE the update batch
 *     (batch_end first, batch_begin after): the first overlay
 *     attempt performed them inside the permanent rendering batch
 *     and the overlay never came down. batch_end before a
 *     transition outputs the pending cell diffs; batch_begin after
 *     re-defers the rendering.
 * ####################################################################### */
static void prompt_session (int w)
{
	unsigned long	pr;
	unsigned long	pc;
	unsigned long	status;
	int		srow;			/* the pending cursor, saved	*/
	int		scol;			/* across a re-create		*/
	unsigned	sattr;
	int		pcol;			/* the session's column		*/
	int		pwid;			/*   and the overlay's width	*/

	if (w == TS_WIN_PROMPT)
	{
		if (prompt_pasted
			&& (wcol[TS_WIN_PROMPT] < wox[TS_WIN_PROMPT]
			|| wcol[TS_WIN_PROMPT] >= wox[TS_WIN_PROMPT]
			+ wwid[TS_WIN_PROMPT]))
		{
			/* A CHAINED MESSAGE at a different column: the
			 * ^K- menu hint's session is still open while
			 * its menu key is read (reads never end a
			 * session), and the abandon prompt now lands
			 * LEFT of the hint's tiny overlay - the write's
			 * offset into it would be negative, smg$put_chars
			 * would fail, and the message would be swallowed
			 * (the old full-width geometry masked this by
			 * accident). The session FOLLOWS the prompt's
			 * own geometry: out-of-span means re-create. */
			prompt_teardown ();
		}
		if (!prompt_pasted)
		{
			/* THE OVERLAY'S GEOMETRY (the transparency fix,
			 * bug 4a): the display is created at the
			 * PROMPT'S OWN column (the tracked cursor the
			 * writer is about to use) with the width to the
			 * right edge, so the cells before it are never
			 * covered - the edit row's text shows around the
			 * prompt natively, with its own attributes, and
			 * the session end reveals the covered span. The
			 * display is PER-SESSION (deleted at the end),
			 * so it is created here at the session's own
			 * geometry - with the writer's pending cursor
			 * saved around the_create's reset. */
			if (have[TS_WIN_PROMPT])
			{
				prompt_teardown ();	/* a stale display
							 * at the wrong
							 * geometry */
			}
			pcol = wcol[TS_WIN_PROMPT];
			if (pcol < 0)
			{
				pcol = 0;
			}
			if (pcol >= TS_COLS)
			{
				pcol = TS_COLS - 1;
			}
			pwid = TS_COLS - pcol;
			srow = wrow[TS_WIN_PROMPT];
			scol = wcol[TS_WIN_PROMPT];
			sattr = wattr[TS_WIN_PROMPT];
			if (!(the_create (TS_WIN_PROMPT, 1, pwid,
				helplines + 2, 0, 0) & 1))
			{
				return;			/* the prompt stays unavailable */
			}
			wrow[TS_WIN_PROMPT] = srow;
			wcol[TS_WIN_PROMPT] = scol;
			wattr[TS_WIN_PROMPT] = sattr;
			wox[TS_WIN_PROMPT] = pcol;
			pr = (unsigned long) (helplines + 3);	/* SMG counts from 1 */
			pc = (unsigned long) (pcol + 1);
			batch_end ();
			status = smg$paste_virtual_display (&dsp[TS_WIN_PROMPT],
				&pbid, &pr, &pc);
			if (status & 1)
			{
				prompt_pasted = 1;
			}
			batch_begin ();
		}
		return;
	}
	prompt_teardown ();		/* A write to another window ends
					 * the session (the primary
					 * trigger); the pending mark is
					 * spent either way */
	prompt_pending = 0;
}
/* #######################################################################
 * static unsigned long the_rend (unsigned attr)
 * purpose:
 *     Map the core's TS_ATTR_* bits onto SMG's video rendition bits.
 * returns:
 *     The rendition mask for smg$put_chars' rendition-set argument.
 * parameters:
 *     unsigned attr: the TS_ATTR_* bits.
 * notes:
 *     SMG$M_BLINK exists but has no TS_ATTR_* counterpart - the
 *     editor is monochrome by design.
 * ####################################################################### */
static unsigned long the_rend (unsigned attr)
{
	unsigned long	r;

	r = 0;
	if (attr & TS_ATTR_BOLD)
	{
		r |= SMG$M_BOLD;
	}
	if (attr & TS_ATTR_UL)
	{
		r |= SMG$M_UNDERLINE;
	}
	if (attr & TS_ATTR_REV)
	{
		r |= SMG$M_REVERSE;
	}
	return (r);
}
/* #######################################################################
 * static void the_fatal (char *what, unsigned long status)
 * purpose:
 *     Report a fatal SMG failure and terminate: the terminal is
 *     released FIRST (ts_term_done is idempotent and restores the
 *     terminal state), so the diagnostics print on a terminal SMG no
 *     longer owns, and the process exits with the SMG condition
 *     value itself - an actual VMS failure condition, not a small
 *     integer.
 * returns:
 *     Does not return.
 * parameters:
 *     char *what: the failing step (the routine and the object).
 *     unsigned long status: the SMG condition value.
 * notes:
 *     exit() hands the condition value to DCL, which can print the
 *     matching message text. Avoids recursive cleanup: ts_term_done
 *     ignores individual SMG failures during teardown.
 * ####################################################################### */
static void the_fatal (char *what, unsigned long status)
{
	ts_term_done ();
	fprintf (stderr, "TextStar: %s failed, SMG status = %08X\n",
		what, (unsigned int) status);
	exit ((int) status);
}
/* #######################################################################
 * static void batch_begin (void)
 * purpose:
 *     Open a pasteboard update batch: physical output is deferred
 *     until the matching batch_end(). Rendering always runs inside a
 *     batch so the terminal is not rewritten per character or cell.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Nested calls are ignored, and the tracked state changes only
 *     after a successful SMG call - a batch is never marked open
 *     that SMG did not open.
 * ####################################################################### */
static void batch_begin (void)
{
	unsigned long	status;

	if (batch_active || !pb_ok)
	{
		return;
	}
	status = smg$begin_pasteboard_update (&pbid);
	if (!(status & 1))
	{
		return;
	}
	batch_active = 1;
}
/* #######################################################################
 * static void batch_end (void)
 * purpose:
 *     Close the open update batch: the accumulated physical output
 *     (the cell diffs) is written to the terminal.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Never ends a batch that was not successfully started. The
 *     tracked state clears only after a successful SMG call; a
 *     failing end is retried by the next flush.
 * ####################################################################### */
static void batch_end (void)
{
	unsigned long	status;

	if (!batch_active)
	{
		return;
	}
	status = smg$end_pasteboard_update (&pbid);
	if (!(status & 1))
	{
		return;
	}
	batch_active = 0;
}
/* #######################################################################
 * static unsigned long terminal_save (void)
 * purpose:
 *     Assign an I/O channel to the interactive terminal and retrieve
 *     its current characteristics: the pristine driver state,
 *     captured BEFORE SMG initialization modifies anything.
 * returns:
 *     SS$_NORMAL on success, the failing condition value otherwise
 *     (the immediate system-service status, or the IOSB completion
 *     status for the synchronous QIO).
 * parameters:
 *     None.
 * notes:
 *     The channel goes to SYS$COMMAND:, the interactive terminal -
 *     the same device the SMG pasteboard and keyboard default to -
 *     rather than a possibly-redirected SYS$INPUT or SYS$OUTPUT.
 *     The characteristics buffer is the 12-byte terminal sense-mode
 *     layout: longword 0 carries the device class, device type and
 *     page width, longword 1 the basic characteristics (TT$M_*,
 *     including TTSYNC), longword 2 the extended characteristics
 *     (TT2$M_*, including PASTHRU). Nothing is interpreted or
 *     modified here - the buffer is captured verbatim for the
 *     restore.
 * ####################################################################### */
static unsigned long terminal_save (void)
{
	$DESCRIPTOR (ttdev, "SYS$COMMAND:");
	unsigned short	iosb[4];
	unsigned long	status;

	status = sys$assign (&ttdev, &tt_chan, 0, 0);
	if (!(status & 1))
	{
		return (status);
	}
	chan_ok = 1;
	iosb[0] = iosb[1] = iosb[2] = iosb[3] = 0;
	status = sys$qiow (0, tt_chan, IO$_SENSEMODE, iosb, 0, 0,
		tt_saved, sizeof (tt_saved), 0, 0, 0, 0);
	if (!(status & 1))
	{
		return (status);
	}
	if (!(iosb[0] & 1))
	{
		return ((unsigned long) iosb[0]);
	}
	tt_saved_ok = 1;
	return (SS$_NORMAL);
}
/* #######################################################################
 * static unsigned long terminal_raw (void)
 * purpose:
 *     Apply the raw-input characteristics to the terminal: set
 *     TT2$M_PASTHRU (the driver passes the control characters
 *     through instead of acting on them) and clear TT$M_TTSYNC (the
 *     driver's XON/XOFF flow control, which consumes Ctrl+Q and
 *     Ctrl+S). Everything else is preserved from the saved state.
 * returns:
 *     SS$_NORMAL on success, the failing condition value otherwise.
 * parameters:
 *     None.
 * notes:
 *     Called AFTER SMG initialization: SMG$CREATE_PASTEBOARD
 *     modifies the terminal characteristics itself (echo handling),
 *     so the raw settings must be applied after SMG's own changes -
 *     and they are applied to the CURRENT characteristics (a fresh
 *     SENSEMODE), not to the pre-SMG saved state, so SMG's legitimate
 *     changes survive. Must be called after terminal_save().
 *     Modifies only longword 1 (the basic characteristics: TTSYNC
 *     cleared) and longword 2 (the extended characteristics: PASTHRU
 *     set); longword 0 (device class, device type, page width) is
 *     preserved byte-for-byte. Disabling TTSYNC removes the
 *     terminal-side XON/XOFF output flow control while TextStar
 *     runs - intentional: Ctrl+S and Ctrl+Q are editor commands.
 * ####################################################################### */
static unsigned long terminal_raw (void)
{
	unsigned long	current[3];
	unsigned long	newmode[3];
	unsigned short	iosb[4];
	unsigned long	status;

	if (!tt_saved_ok || !chan_ok)
	{
		return (SS$_BADPARAM);
	}
	status = sys$qiow (0, tt_chan, IO$_SENSEMODE, iosb, 0, 0,
		current, sizeof (current), 0, 0, 0, 0);
	if (!(status & 1))
	{
		return (status);
	}
	if (!(iosb[0] & 1))
	{
		return ((unsigned long) iosb[0]);
	}
	memcpy (newmode, current, sizeof (newmode));
	newmode[1] &= ~TT$M_TTSYNC;	/* basic characteristics */
	newmode[2] |= TT2$M_PASTHRU;	/* extended characteristics */
	status = sys$qiow (0, tt_chan, IO$_SETMODE, iosb, 0, 0,
		newmode, sizeof (newmode), 0, 0, 0, 0);
	if (!(status & 1))
	{
		return (status);
	}
	if (!(iosb[0] & 1))
	{
		return ((unsigned long) iosb[0]);
	}
	tt_modified = 1;
	return (SS$_NORMAL);
}
/* #######################################################################
 * static void terminal_restore (void)
 * purpose:
 *     Restore the original terminal characteristics saved by
 *     terminal_save().
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Called after SMG's teardown, so SMG's own cleanup cannot
 *     overwrite the restored configuration. Restores the original
 *     12-byte characteristics buffer with both the service status
 *     and the IOSB completion status checked; the modified flag
 *     clears only when both indicate success, so a failing restore
 *     is retried if the cleanup runs again. Best effort: a failing
 *     restore does not preempt the remaining cleanup.
 * ####################################################################### */
static void terminal_restore (void)
{
	unsigned short	iosb[4];
	unsigned long	status;

	if (!tt_modified || !chan_ok || !tt_saved_ok)
	{
		return;
	}
	iosb[0] = iosb[1] = iosb[2] = iosb[3] = 0;
	status = sys$qiow (0, tt_chan, IO$_SETMODE, iosb, 0, 0,
		tt_saved, sizeof (tt_saved), 0, 0, 0, 0);
	if ((status & 1) && (iosb[0] & 1))
	{
		tt_modified = 0;
	}
}
/* #######################################################################
 * static void terminal_release (void)
 * purpose:
 *     Deassign the terminal I/O channel.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The last step of the teardown, after the characteristics are
 *     restored. Best effort.
 * ####################################################################### */
static void terminal_release (void)
{
	if (!chan_ok)
	{
		return;
	}
	sys$dassgn (tt_chan);
	chan_ok = 0;
	tt_chan = 0;
}
/* #######################################################################
 * static void put_text (int w, char *s, int len, unsigned attr)
 * purpose:
 *     The one cell writer: paint len bytes at the window's tracked
 *     cursor with an explicit rendition and advance the tracked
 *     column. Everything the core draws funnels through here.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     char *s: the bytes (printable - the core renders control
 *         characters itself, exactly as it does for curses).
 *     int len: the byte count (clipped to the display's width).
 *     unsigned attr: the TS_ATTR_* bits to wear.
 * notes:
 *     The overlay lifecycle runs BEFORE the availability gate: a
 *     prompt write can re-create the display the previous session
 *     deleted (prompt_session owns that), and a write to any other
 *     window ends a live session - the gate must not cut the
 *     lifecycle off. The descriptor carries the length; SMG$PUT_CHARS
 *     receives the
 *     start row/column, an absent flags argument (no wrapping - the
 *     editor's geometry never wraps and the write is clipped at the
 *     right edge here), the rendition-set for the requested
 *     rendition, and absent rendition-complement/character-set. The
 *     tracked cursor advances only after a successful write. The
 *     write splits at newline bytes with waddstr's semantics: the
 *     '\n' advances the tracked row and resets the column, so the
 *     core's multi-line writers render as they do on curses.
 * ####################################################################### */
static void put_text (int w, char *s, int len, unsigned attr)
{
	static struct dsc$descriptor_s d;
	unsigned long	status;
	unsigned long	rend;
	unsigned long	row;
	unsigned long	col;
	int	avail;
	int	run;			/* the scan up to the next '\n'	*/
	int	seg;			/* the written (clipped) part	*/

	if (len <= 0)
	{
		return;
	}
	prompt_session (w);		/* The overlay lifecycle first: it
					 * can re-create the prompt display
					 * the previous session deleted */
	if (!have[w])
	{
		return;			/* the window stays unavailable */
	}
	if (wrow[w] < 0)
	{
		wrow[w] = 0;
	}
	if (wcol[w] < 0)
	{
		wcol[w] = 0;
	}
	while (len > 0)
	{
		/* The write splits at newline bytes exactly as curses'
		 * waddstr does: the '\n' advances the row instead of
		 * landing as a cell - the core's multi-line writers
		 * (the ^K I info screen's fields) rely on that. */
		run = 0;
		while (run < len && s[run] != '\n')
		{
			run++;
		}
		seg = run;
		avail = TS_COLS - wcol[w];
		if (seg > avail)
		{
			seg = avail;		/* past the right edge: clip */
		}
		if (seg > 0)
		{
			d.dsc$w_length = (unsigned short) seg;
			d.dsc$b_dtype = DSC$K_DTYPE_T;
			d.dsc$b_class = DSC$K_CLASS_S;
			d.dsc$a_pointer = s;
			row = (unsigned long) (wrow[w] + 1);	/* SMG counts from 1 */
			col = (unsigned long) (wcol[w] - wox[w] + 1);
			rend = the_rend (attr);
			status = smg$put_chars (&dsp[w], &d, &row, &col,
				0, &rend, 0, 0);
			if (!(status & 1))
			{
				return;			/* no cursor advance after
							 * a failure */
			}
			wcol[w] += seg;
		}
		s += run;
		len -= run;
		if (len > 0)			/* s[0] == '\n' */
		{
			wrow[w]++;		/* waddstr's row advance	*/
			wcol[w] = 0;
			s++;
			len--;
		}
	}
}
/* #######################################################################
 * static void place_cursor (int w)
 * purpose:
 *     Make window w the owner of the physical cursor (at its tracked
 *     position) for the next pasteboard output - the leaveok
 *     contract in backend form.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     The status and ruler windows NEVER own the cursor (their
 *     refreshes must not move it - the flicker fix); the edit and
 *     prompt windows are editing surfaces and do - and a window
 *     without a display (the prompt between its per-session
 *     lifetimes) never does: set_cursor_abs on display id 0 is a
 *     silent SMG failure. The coordinates
 *     are clamped into the edit display: a logical cursor standing
 *     immediately beyond the last column must not produce an
 *     invalid SMG row/column.
 * ####################################################################### */
static void place_cursor (int w)
{
	unsigned long	row;
	unsigned long	col;

	if (w == TS_WIN_STATUS || w == TS_WIN_RULER || !have[w])
	{
		return;
	}
	if (!have[TS_WIN_EDIT])
	{
		return;
	}
	row = (unsigned long) (wrow[w] + 1);	/* SMG counts from 1 */
	col = (unsigned long) (wcol[w] - wox[w] + 1);
	if (row < 1)
	{
		row = 1;
	}
	if (row > (unsigned long) editlines)
	{
		row = (unsigned long) editlines;
	}
	if (col < 1)
	{
		col = 1;
	}
	if (col > (unsigned long) wwid[w])
	{
		col = (unsigned long) wwid[w];
	}
	smg$set_cursor_abs (&dsp[w], &row, &col);
}
/* #######################################################################
 * static unsigned long the_create (int w, int rows, int cols,
 *     int srow, int scol, int paste)
 * purpose:
 *     Create window w's virtual display (rows x cols) and, when
 *     paste is set, paste it at the screen position; reset the
 *     window's tracked cursor and attribute state. A window is
 *     marked available after the creation (and the paste, when
 *     requested) succeeded.
 * returns:
 *     The SMG condition value of the first failing call, SS$_NORMAL
 *     on success.
 * parameters:
 *     int w: the ts_win window.
 *     int rows, int cols: the display's size.
 *     int srow, int scol: the paste position (0-based screen
 *         coordinates, converted here).
 *     int paste: 1 = paste now, 0 = create only (the prompt
 *         display, which is pasted when its session starts).
 * notes:
 *     On a failed paste the successfully created but unpasted
 *     display is deleted again, so no orphan display survives. A
 *     failure leaves have[w] clear: every write into the window
 *     no-ops until the caller handles the condition.
 * ####################################################################### */
static unsigned long the_create (int w, int rows, int cols,
	int srow, int scol, int paste)
{
	unsigned long	d;
	unsigned long	r;
	unsigned long	c;
	unsigned long	pr;
	unsigned long	pc;
	unsigned long	status;

	if (rows < 1 || cols < 1 || srow < 0 || scol < 0)
	{
		return (SS$_BADPARAM);
	}
	r = (unsigned long) rows;
	c = (unsigned long) cols;
	pr = (unsigned long) (srow + 1);	/* SMG counts from 1 */
	pc = (unsigned long) (scol + 1);
	status = smg$create_virtual_display (&r, &c, &d);
	if (!(status & 1))
	{
		return (status);
	}
	if (paste)
	{
		status = smg$paste_virtual_display (&d, &pbid, &pr, &pc);
		if (!(status & 1))
		{
			smg$delete_virtual_display (&d);	/* no orphan displays */
			return (status);
		}
	}
	dsp[w] = d;
	have[w] = 1;
	wrow[w] = 0;
	wcol[w] = 0;
	wattr[w] = TS_ATTR_NORMAL;
	wox[w] = 0;
	wwid[w] = cols;
	return (SS$_NORMAL);
}
/* #######################################################################
 * void ts_term_init (void)
 * purpose:
 *     Bring the terminal up: the SMG pasteboard (its size defines
 *     TS_COLS/TS_LINES), a virtual keyboard, the three virtual
 *     displays (status, ruler, edit - the prompt shares the edit
 *     display's first row), and the update batch that defers
 *     physical output during rendering.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The initialization sequence follows the raw-input work order:
 *     the terminal channel is assigned and the pristine
 *     characteristics are saved before SMG initialization touches
 *     the terminal, the CLI Ctrl+T/Ctrl+Y interceptors are disabled,
 *     the SMG pasteboard and virtual keyboard are created, the
 *     raw-input characteristics are applied (after SMG's own
 *     characteristic changes), the update batch is opened, and the
 *     displays complete the setup. Reads helplines (the help
 *     overlay's height) and writes editlines and TS_COLS/TS_LINES.
 *     main() performs the 80-column check after this returns; this
 *     function validates that the remaining edit geometry is usable.
 *     Every failure releases what was created (ts_term_done is
 *     idempotent and restores the terminal), reports the routine and
 *     condition value on the restored terminal, and exits with the
 *     condition value itself.
 * ####################################################################### */
void ts_term_init (void)
{
	unsigned long	rows;
	unsigned long	cols;
	unsigned long	mask;
	unsigned long	status;

	rows = 0;
	cols = 0;
	status = terminal_save ();
	if (!(status & 1))
	{
		the_fatal ("terminal save (SYS$ASSIGN/IO$_SENSEMODE)", status);
	}
	mask = LIB$M_CLI_CTRLT | LIB$M_CLI_CTRLY;
	status = lib$disable_ctrl (&mask, &ctrl_saved);
	if (!(status & 1))
	{
		the_fatal ("lib$disable_ctrl", status);
	}
	ctrl_saved_ok = 1;
	ctrl_disabled = 1;
	status = smg$create_pasteboard (&pbid, 0, &rows, &cols);
	if (!(status & 1))
	{
		the_fatal ("smg$create_pasteboard", status);
	}
	pb_ok = 1;
	TS_COLS = (int) cols;
	TS_LINES = (int) rows;
	editlines = TS_LINES - helplines - 2;	/* Status line + ruler on top */
	if (editlines < 1)
	{
		the_fatal ("terminal geometry (edit window)", SS$_BADPARAM);
	}
	status = smg$create_virtual_keyboard (&kbid);
	if (!(status & 1))
	{
		the_fatal ("smg$create_virtual_keyboard", status);
	}
	kbd_ok = 1;
	status = terminal_raw ();
	if (!(status & 1))
	{
		the_fatal ("terminal raw (IO$_SETMODE)", status);
	}
	batch_begin ();

	/* Set up the windows: the status line, the tab ruler and the
	 * edit window are pasted immediately; the PROMPT display is
	 * created PER SESSION, at the prompt's own column with the
	 * width to the right edge (prompt_session) - the overlay covers
	 * only the cells the prompt paints, so the edit row shows
	 * around it natively. */
	status = the_create (TS_WIN_STATUS, 1, TS_COLS, 0, 0, 1);
	if (!(status & 1))
	{
		the_fatal ("smg$create_virtual_display (status line)", status);
	}
	status = the_create (TS_WIN_RULER, 1, TS_COLS, 1, 0, 1);
	if (!(status & 1))
	{
		the_fatal ("smg$create_virtual_display (tab ruler)", status);
	}
	status = the_create (TS_WIN_EDIT, editlines, TS_COLS,
		helplines + 2, 0, 1);
	if (!(status & 1))
	{
		the_fatal ("smg$create_virtual_display (edit window)", status);
	}
	/* TS_WIN_HELP stays uncreated - the persistent help window is
	 * dead code upstream (never assigned in the curses backend). */

	ts_cursor_visible (1);
}
/* #######################################################################
 * void ts_term_layout (void)
 * purpose:
 *     Recreate the window geometry after the help overlay's height
 *     changed (toggle_help): the edit display is destroyed and
 *     recreated; the status and ruler displays keep their geometry,
 *     and the prompt display dies with the session (it is created
 *     per session at the prompt's own column anyway).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Reads helplines, writes editlines. On a failed recreation the
 *     edit window stays marked unavailable (its writes no-op)
 *     instead of running against a deleted display.
 * ####################################################################### */
void ts_term_layout (void)
{
	unsigned long	status;

	if (!have[TS_WIN_EDIT])
	{
		return;
	}
	prompt_teardown ();			/* a live session dies with
						 * the old geometry; the
						 * next session creates
						 * its own display */
	prompt_pending = 0;
	smg$delete_virtual_display (&dsp[TS_WIN_EDIT]);
	dsp[TS_WIN_EDIT] = 0;
	have[TS_WIN_EDIT] = 0;
	editlines = TS_LINES - helplines - 2;	/* Status line + ruler on top */
	status = the_create (TS_WIN_EDIT, editlines, TS_COLS,
		helplines + 2, 0, 1);
	if (!(status & 1))
	{
		return;
	}
}
/* #######################################################################
 * void ts_term_resize (void)
 * purpose:
 *     No-op: SMG's pasteboard size is fixed at session start and VMS
 *     delivers no window-size events to the application, so the op
 *     never fires. Part of the ts_ surface for the curses backends'
 *     terminal-resize support.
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
 *     Give the terminal back: close any open update batch, delete
 *     each owned virtual display exactly once, delete the virtual
 *     keyboard, delete the pasteboard (SMG restores the terminal
 *     state it saved at creation), and clear the pushback stack.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The termination sequence mirrors the initialization in
 *     reverse, with SMG's teardown first: the update batch is
 *     closed, each owned virtual display is deleted exactly once,
 *     the virtual keyboard and the pasteboard are released, and only
 *     then are the original terminal characteristics restored, the
 *     CLI control-character mask re-enabled, and the terminal
 *     channel deassigned - so SMG's own cleanup cannot overwrite the
 *     restored configuration. Safe to call after successful,
 *     partially successful and failed initialization, and more than
 *     once: ownership is tracked explicitly and every identifier is
 *     cleared after its delete. Individual SMG and driver failures
 *     during teardown are ignored (best effort) - a failing cleanup
 *     must not recurse or preempt the remaining releases.
 * ####################################################################### */
void ts_term_done (void)
{
	int	i;

	batch_end ();
	for (i = 0; i < TS_WIN_COUNT; i++)
	{
		if (have[i] && dsp[i] != 0)
		{
			smg$delete_virtual_display (&dsp[i]);
			dsp[i] = 0;
		}
		have[i] = 0;
	}
	prompt_pasted = 0;
	prompt_pending = 0;
	if (kbd_ok)
	{
		smg$delete_virtual_keyboard (&kbid);
		kbd_ok = 0;
		kbid = 0;
	}
	if (pb_ok)
	{
		smg$delete_pasteboard (&pbid);
		pb_ok = 0;
		pbid = 0;
	}
	terminal_restore ();
	if (ctrl_disabled)
	{
		lib$enable_ctrl (&ctrl_saved, 0);
		ctrl_disabled = 0;
		ctrl_saved_ok = 0;
	}
	terminal_release ();
	pcount = 0;				/* the pushback dies too */
}
/* #######################################################################
 * void ts_term_recover (void)
 * purpose:
 *     Re-enter the backend after the core ran an external process
 *     on the terminal (the shell escape): do_shell tears the whole
 *     backend down (ts_term_done) before spawning so the command
 *     owns the terminal, and calls this once it has its ENTER.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The full re-initialization: ts_term_init is re-runnable after
 *     a ts_term_done (every ownership flag and id was cleared), so
 *     the pasteboard, the keyboard, the raw-input mode and the
 *     displays come up exactly as at startup - and a failure is
 *     fatal exactly as at startup (an editor without a terminal
 *     cannot continue). The curses backend implements this as a
 *     NO-OP: old curses re-enters itself at the next refresh, the
 *     endwin/system/refresh shell-out idiom the 1995 original
 *     relied on.
 * ####################################################################### */
void ts_term_recover (void)
{
	ts_term_init ();
}
/* #######################################################################
 * void ts_set_cursor (int w, int row, int col)
 * purpose:
 *     Position the cursor in window w (0-based row/col in the
 *     window's own coordinates).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int row, int col: 0-based position.
 * notes:
 *     Tracked only - the physical cursor is placed at flush/refresh
 *     (and only for the editing surfaces, see place_cursor()).
 * ####################################################################### */
void ts_set_cursor (int w, int row, int col)
{
	wrow[w] = row;
	wcol[w] = col;
}
/* #######################################################################
 * void ts_attr_set (int w, unsigned attr)
 * purpose:
 *     Set the window's attribute state: the characters written
 *     afterwards (ts_addch/ts_addstr) wear it.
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
/* #######################################################################
 * void ts_attr_on (int w, unsigned attr)
 * purpose:
 *     Add attribute bits to the window's state (an OR).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_attr_on (int w, unsigned attr)
{
	wattr[w] |= attr;
}
/* #######################################################################
 * void ts_attr_off (int w, unsigned attr)
 * purpose:
 *     Remove attribute bits from the window's state.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_attr_off (int w, unsigned attr)
{
	wattr[w] &= ~attr;
}
/* #######################################################################
 * void ts_addch (int w, int ch)
 * purpose:
 *     Write one character into window w at the cursor, wearing the
 *     window's current attribute state (ts_attr_set/on/off).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int ch: the character (0x00-0xFF).
 * ####################################################################### */
void ts_addch (int w, int ch)
{
	static char one[1];

	one[0] = (char) ch;
	put_text (w, one, 1, wattr[w]);
}
/* #######################################################################
 * void ts_addstr (int w, char *s)
 * purpose:
 *     Write a string into window w at the cursor, wearing the
 *     window's current attribute state.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     char *s: the text (NUL-terminated).
 * ####################################################################### */
void ts_addstr (int w, char *s)
{
	put_text (w, s, (int) strlen (s), wattr[w]);
}
/* #######################################################################
 * void ts_put_cell (int w, int ch, unsigned attr)
 * purpose:
 *     Write one character with an EXPLICIT attribute, ignoring the
 *     window's state - for the composed per-cell cases (the block
 *     highlight, the bold [EOF] marker, the reverse ruler).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int ch: the character.
 *     unsigned attr: the TS_ATTR_* bits.
 * ####################################################################### */
void ts_put_cell (int w, int ch, unsigned attr)
{
	static char one[1];

	one[0] = (char) ch;
	put_text (w, one, 1, attr);
}
/* #######################################################################
 * void ts_clrtoeol (int w)
 * purpose:
 *     Clear window w from the cursor to the end of the row (with
 *     the window's background, not the attribute state); the cursor
 *     does not move.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     Painted as blanks in chunks (display.c's own workaround for
 *     older curses): only the proven SMG$PUT_CHARS call is used, and
 *     chunking keeps the operation working for any terminal width
 *     without a fixed-size cap. SMG's cell diff makes no-op blanks
 *     free on the wire.
 * ####################################################################### */
void ts_clrtoeol (int w)
{
	static char run[128];
	int	col;
	int	n;
	int	chunk;

	if (!have[w])
	{
		return;
	}
	if (wcol[w] < 0)
	{
		wcol[w] = 0;
	}
	n = TS_COLS - wcol[w];
	if (n <= 0)
	{
		return;
	}
	col = wcol[w];
	while (n > 0)
	{
		chunk = (n > (int) sizeof (run)) ? (int) sizeof (run) : n;
		memset (run, ' ', chunk);
		put_text (w, run, chunk, TS_ATTR_NORMAL);
		n -= chunk;
	}
	wcol[w] = col;			/* clrtoeol does not move the cursor */
}
/* #######################################################################
 * void ts_erase (int w)
 * purpose:
 *     Clear window w entirely; the cursor does not move.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     Each window erases its own display - erasing the prompt clears
 *     the prompt overlay's row, not the edit window's text.
 * ####################################################################### */
void ts_erase (int w)
{
	if (!have[w])
	{
		return;
	}
	smg$erase_display (&dsp[w]);
}
/* #######################################################################
 * void ts_rule (int w, unsigned attr)
 * purpose:
 *     Draw a horizontal rule across window w's full width at the
 *     cursor's row: the curses backend uses its line-drawing
 *     character, a plain backend uses dashes.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     unsigned attr: the attribute bits.
 * notes:
 *     One put_text per chunk of dashes instead of one SMG call per
 *     character.
 * ####################################################################### */
void ts_rule (int w, unsigned attr)
{
	static char run[128];
	int	n;
	int	chunk;
	int	i;

	if (!have[w])
	{
		return;
	}
	if (wcol[w] < 0)
	{
		wcol[w] = 0;
	}
	n = TS_COLS - wcol[w];
	while (n > 0)
	{
		chunk = (n > (int) sizeof (run)) ? (int) sizeof (run) : n;
		for (i = 0; i < chunk; i++)
		{
			run[i] = '-';
		}
		put_text (w, run, chunk, attr);
		n -= chunk;
	}
}
/* #######################################################################
 * void ts_copy_bg (void)
 * purpose:
 *     Copy the edit window's background under the prompt line
 *     (curses quirk workaround: affects the next overwrite only).
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     No-op on SMG: the transparency it provides on curses comes
 *     from the overlay's GEOMETRY here - the prompt display is
 *     created at the prompt's own column and covers only the cells
 *     the prompt paints, so the edit row's text shows around it
 *     natively, with its own attributes. There is nothing to copy.
 * ####################################################################### */
void ts_copy_bg (void)
{
}
/* #######################################################################
 * void ts_touch (int w)
 * purpose:
 *     Mark window w as wholly changed so the next flush repaints
 *     every cell (curses quirk workaround; needed for DEC).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     THE OVERLAY'S DISMISSAL MARK on the edit window: prompt()
 *     ends with this touch, and on curses the next main-loop flush
 *     repaints the edit over the prompt's leftovers - the message
 *     disappears on ANY key, whether or not the cycle wrote
 *     anything. The SMG mirror: the touch arms prompt_pending, and
 *     the next refresh/update of any window other than the prompt
 *     executes the teardown (see ts_refresh/ts_update). The touch
 *     alone never tears down - the prompt stays visible while it
 *     is being answered.
 * ####################################################################### */
void ts_touch (int w)
{
	if (w == TS_WIN_EDIT)
	{
		prompt_pending = 1;
	}
}
/* #######################################################################
 * void ts_update (int w)
 * purpose:
 *     Window w's changes are queued for the physical screen but the
 *     cursor is not moved yet (the flicker architecture: several
 *     ts_update calls, then ONE ts_flush).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     No-op on SMG: virtual display writes are always virtual; the
 *     physical output happens once, when the update batch is ended.
 *     A pending overlay dismissal (ts_touch) is executed here when
 *     w is not the prompt window - the curses timing of "the edit
 *     repaints over the prompt at the next flush". display()'s tail
 *     updates the edit window, so every main-loop cycle spends the
 *     mark, written or not.
 * ####################################################################### */
void ts_update (int w)
{
	if (w != TS_WIN_PROMPT && prompt_pending)
	{
		prompt_teardown ();
		prompt_pending = 0;
	}
}
/* #######################################################################
 * void ts_flush (void)
 * purpose:
 *     One physical update for everything queued: the cell diffs are
 *     written and the terminal cursor ends at the edit window's
 *     cursor position.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Ends the update batch (which writes the diffs) and re-opens
 *     it, so rendering stays deferred after the flush. SMG's
 *     pasteboard output is diff-based (its whole design point on
 *     9600-baud VTs), so the flicker/speed architecture holds
 *     without the curses leaveok/idlok machinery.
 * ####################################################################### */
void ts_flush (void)
{
	place_cursor (TS_WIN_EDIT);
	batch_end ();
	batch_begin ();
}
/* #######################################################################
 * void ts_refresh (int w)
 * purpose:
 *     Update window w and flush immediately - the cursor travels
 *     to this window (the callers know and accept it).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     The status and ruler windows still never own the cursor (the
 *     leaveok contract, place_cursor()). A pending overlay
 *     dismissal (ts_touch) is executed before the flush when w is
 *     not the prompt window - key_scan's warning-dismissal refresh
 *     of the edit window lands here, which is how a message
 *     disappears on ANY key even when the cycle writes nothing.
 * ####################################################################### */
void ts_refresh (int w)
{
	if (w != TS_WIN_PROMPT && prompt_pending)
	{
		prompt_teardown ();
		prompt_pending = 0;
	}
	place_cursor (w);
	batch_end ();
	batch_begin ();
}
/* #######################################################################
 * void ts_scroll_ok (int w, int on)
 * purpose:
 *     Permit or forbid hardware scrolling / the hardware line ops
 *     for window w. The core toggles this around the incremental
 *     repaints (an old curses bug makes the hardware codes bad on
 *     full pages).
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 *     int on: 1 = permitted, 0 = forbidden.
 * notes:
 *     No-op on SMG: there are no hardware line ops to permit - the
 *     core repaints the affected rows itself (the non-DOS paths).
 * ####################################################################### */
void ts_scroll_ok (int w, int on)
{
	(void) w;
	(void) on;
}
/* #######################################################################
 * void ts_delete_line (int w)
 * purpose:
 *     The hardware line operation: delete the cursor's row in
 *     window w, the rows below shift up. Only used on the DOS
 *     backend paths (PDCurses' VGA memmove); ncurses' variant
 *     desyncs the display at the marker boundary.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     No-op on SMG: like the UNIX paths, the core repaints instead
 *     (display.c's virtual-screen logic).
 * ####################################################################### */
void ts_delete_line (int w)
{
	(void) w;
}
/* #######################################################################
 * void ts_insert_line (int w)
 * purpose:
 *     The hardware line operation: insert a blank row at the
 *     cursor's row in window w, the rows below shift down. DOS
 *     paths only, like ts_delete_line.
 * returns:
 *     Nothing.
 * parameters:
 *     int w: the ts_win window.
 * notes:
 *     No-op on SMG: like the UNIX paths, the core repaints instead
 *     (display.c's virtual-screen logic).
 * ####################################################################### */
void ts_insert_line (int w)
{
	(void) w;
}
/* #######################################################################
 * static int kbd_eof (unsigned long status)
 * purpose:
 *     Recognize SMG's Ctrl+Z EOF condition and recover from it: the
 *     read that returns this status has latched the virtual keyboard
 *     in the EOF state (every subsequent read fails with the same
 *     condition), so the keyboard is deleted and re-created - the
 *     same recovery pattern the prompt overlay's re-create fixed.
 * returns:
 *     1 when the status was the Ctrl+Z EOF (and the keyboard was
 *     re-created), 0 otherwise (nothing was done).
 * parameters:
 *     unsigned long status: the read's condition value.
 * notes:
 *     The caller translates the recognized EOF into the literal
 *     Ctrl+Z byte - the WordStar scroll command - so the convention
 *     is invisible to the core. A failed re-create leaves kbd_ok
 *     clear: the reads then return -1 (the honest "keyboard gone").
 *     Keyboard operations are not pasteboard rendering; the update
 *     batch state is irrelevant to them.
 * ####################################################################### */
static int kbd_eof (unsigned long status)
{
	if (status != SMG_EOF_COND)
	{
		return (0);
	}
	if (kbd_ok)
	{
		smg$delete_virtual_keyboard (&kbid);
		kbd_ok = 0;
		kbid = 0;
	}
	if (smg$create_virtual_keyboard (&kbid) & 1)
	{
		kbd_ok = 1;
	}
	return (1);
}
/* #######################################################################
 * int ts_read_key (int w)
 * purpose:
 *     Read one key from the virtual keyboard: blocking; the extended
 *     codes are translated to TS_KEY_*, 0x00-0xFF pass through as
 *     characters. Reading completes the pending physical output
 *     first (the curses contract: reading refreshes w).
 * returns:
 *     The key code (a character or a TS_KEY_*), or -1 on a failed
 *     read (the curses ERR pass-through; the caller beeps).
 * parameters:
 *     int w: the ts_win window (its refresh is the point).
 * notes:
 *     The pushback stack is served first (the ULTRIX pattern). The
 *     batch is ended before the read (the keyboard path runs with
 *     batching disabled) and re-opened afterwards, so rendering
 *     stays deferred once the read returns. The terminator code is
 *     a 16-bit value; the blocking read omits the prompt and
 *     timeout arguments.
 *
 *     Ctrl+Z is SMG's EOF convention: the read returns SMG_EOF_COND
 *     (measured; see kbd_eof) and the keyboard latches in the EOF
 *     state. The recognized EOF re-creates the keyboard (kbd_eof)
 *     and returns the literal Ctrl+Z byte - the scroll command -
 *     so one Ctrl+Z neither dies as a failed read nor kills the
 *     following reads.
 * ####################################################################### */
int ts_read_key (int w)
{
	unsigned short	term;
	unsigned long	status;

	if (pcount > 0)
	{
		return (pstack[--pcount]);
	}
	place_cursor (w);
	batch_end ();
	term = 0;
	status = smg$read_keystroke (&kbid, &term, 0, 0);
	batch_begin ();
	if (kbd_eof (status))
	{
		return (CNTRL_Z);		/* the WordStar scroll */
	}
	if (!(status & 1))
	{
		return (-1);
	}
	return (the_key ((int) term));
}
/* #######################################################################
 * int ts_peek_key (void)
 * purpose:
 *     Look at the input queue: the next key if one is waiting, -1 if
 *     the queue is empty. The key is CONSUMED - the callers unread
 *     what they do not want.
 * returns:
 *     The key code, or -1.
 * parameters:
 *     None.
 * notes:
 *     The pushback stack is served first (consuming - key_scan's ESC
 *     probe and macro_drain's drain loop rely on that). Beyond it a
 *     timed keyboard read with a zero-second timeout polls the
 *     terminal: a queued key is read and translated (preserving the
 *     input order, purging nothing), a timeout and any SMG failure
 *     surface as -1. Whether a zero timeout returns immediately on
 *     OpenVMS 5.5 is a hardware-verify item (the file header's
 *     checklist): if it blocks, compile with VMS_SMG_NO_TIMED_PEEK -
 *     ts_peek_key then reports only the pushback stack, and macro
 *     type-ahead suppression degrades to pass-boundary aborts (the
 *     documented upstream limitation).
 *
 *     A queued Ctrl+Z surfaces here as SMG's EOF condition too: the
 *     recognized EOF re-creates the keyboard (kbd_eof) and reports
 *     the literal Ctrl+Z byte - the callers treat it exactly as a
 *     read Ctrl+Z (the ESC probe unreads it, the drain discards
 *     it), and no EOF latch survives into the next blocking read.
 * ####################################################################### */
int ts_peek_key (void)
{
	unsigned short	term;
	unsigned long	timeout;
	unsigned long	status;

	if (pcount > 0)
	{
		return (pstack[--pcount]);
	}
#ifndef VMS_SMG_NO_TIMED_PEEK
	if (!kbd_ok)
	{
		return (-1);
	}
	term = 0;
	timeout = 0;
	status = smg$read_keystroke (&kbid, &term, 0, &timeout);
	if (kbd_eof (status))
	{
		return (CNTRL_Z);		/* a queued Ctrl+Z */
	}
	if (!(status & 1))
	{
		return (-1);		/* the timeout, or a real failure */
	}
#ifdef SMG$K_TRM_TIMEOUT
	if (term == SMG$K_TRM_TIMEOUT)
	{
		return (-1);		/* the timed read's own timeout code */
	}
#endif
	return (the_key ((int) term));
#else
	return (-1);
#endif
}
/* #######################################################################
 * void ts_unread_key (int k)
 * purpose:
 *     Push one key code back: the next ts_read_key/ts_peek_key
 *     delivers it again.
 * returns:
 *     Nothing.
 * parameters:
 *     int k: the key code.
 * notes:
 *     LIFO, like ungetch: key_scan pushes the ESC probe's tail back
 *     in reverse and reads it in the original order. A full stack
 *     drops the key (the curses ungetch behavior on the ULTRIX
 *     shim); the callers never push more than three.
 * ####################################################################### */
void ts_unread_key (int k)
{
	if (pcount < 8)
	{
		pstack[pcount++] = k;
	}
}
/* #######################################################################
 * void ts_beep (void)
 * purpose:
 *     Audio bell.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     Takes the edit display's identifier: SMG$RING_BELL rings the
 *     bell of the terminal the display is pasted on.
 * ####################################################################### */
void ts_beep (void)
{
	if (have[TS_WIN_EDIT])
	{
		smg$ring_bell (&dsp[TS_WIN_EDIT]);
	}
}
/* #######################################################################
 * void ts_cursor_visible (int on)
 * purpose:
 *     The terminal cursor's visibility. Terminals without cursor
 *     hiding (civis) cannot hide it: the call is ignored there
 *     (a hardware limitation).
 * returns:
 *     Nothing.
 * parameters:
 *     int on: 1 = visible, 0 = hidden.
 * notes:
 *     No-op: SMG$SET_CURSOR_MODE exists in the documentation, but
 *     its availability and exact semantics on OpenVMS 5.5 are
 *     unverified, and the flicker architecture does not need it -
 *     SMG moves the physical cursor only at our explicit
 *     set-cursor calls, so there is no travel during writes. The
 *     hardware pass can revisit this against the target's smgdef.h.
 * ####################################################################### */
void ts_cursor_visible (int on)
{
	(void) on;
}
/* #######################################################################
 * char * ts_term_name (void)
 * purpose:
 *     The terminal description's verbose name (for the info screen
 *     and the startup error message).
 * returns:
 *     A static string from the backend (do not free).
 * parameters:
 *     None.
 * ####################################################################### */
char * ts_term_name (void)
{
	return ("OpenVMS SMG pasteboard (VT terminal)");
}
/* #######################################################################
 * static int the_key (int k)
 * purpose:
 *     Translate a keyboard terminator code into the core's TS_KEY_*
 *     vocabulary; ordinary and control characters (0x00-0xFF) pass
 *     through as literal characters.
 * returns:
 *     The TS_KEY_* code or the literal character.
 * parameters:
 *     int k: the keyboard terminator code.
 * notes:
 *     The editing keys map by their documented meanings: Find
 *     (E1) is Home, Insert Here (E2) is Insert-char, Remove (E3) is
 *     the forward delete, Select (E4) is End, Prev/Next Screen
 *     (E5/E6) are PgUp/PgDn. SMG$K_TRM_DELETE is mapped to the
 *     BACKSPACE path (the VT Delete key is a backward delete in
 *     TextStar's terms) under conditional compilation - its exact
 *     meaning on the target is a hardware-verify item. Unsupported
 *     terminator codes (PF keys, keypad digits, ...) pass through
 *     unchanged: the core's key_scan rejects every code above 0xFF
 *     with a beep, so no terminator code can masquerade as a
 *     printable character or a WordStar control command. A -1 (a
 *     failed read) passes through as -1.
 * ####################################################################### */
static int the_key (int k)
{
	switch (k)
	{
	case SMG$K_TRM_UP:		return (TS_KEY_UP);
	case SMG$K_TRM_DOWN:	return (TS_KEY_DOWN);
	case SMG$K_TRM_LEFT:	return (TS_KEY_LEFT);
	case SMG$K_TRM_RIGHT:	return (TS_KEY_RIGHT);
	case SMG$K_TRM_E1:		return (TS_KEY_HOME);	/* Find	  */
	case SMG$K_TRM_E2:		return (TS_KEY_IC);	/* Ins Here */
	case SMG$K_TRM_E3:		return (TS_KEY_DC);	/* Remove	  */
	case SMG$K_TRM_E4:		return (TS_KEY_END);	/* Select  */
	case SMG$K_TRM_E5:		return (TS_KEY_PPAGE);	/* Prev Scr */
	case SMG$K_TRM_E6:		return (TS_KEY_NPAGE);	/* Next Scr */
	case SMG$K_TRM_ENTER:	return (TS_KEY_ENTER);	/* keypad   */
#ifdef SMG$K_TRM_DELETE
	case SMG$K_TRM_DELETE:	return (TS_KEY_BACKSPACE);
#endif
	}
	return (k);
}
