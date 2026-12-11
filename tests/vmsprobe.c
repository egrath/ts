/* #######################################################################
 * vmsprobe.c - TextStar's VMS instrument: terminal setup, a minimal
 * SMG ladder, and a control-key sweep - reported AS IT HAPPENS.
 * purpose:
 *     Verify the environment TextStar's backend depends on, with
 *     nothing of TextStar in between. The terminal is configured for
 *     raw control-character input automatically (the programmatic
 *     equivalent of SET TERMINAL/PASTHRU/NOTTSYNC and SET
 *     NOCONTROL=(T,Y)), the terminal-phase results are printed
 *     immediately, the SMG ladder reports each step on the screen as
 *     it completes, and the control-key sweep echoes every pressed
 *     key's code on the display the moment it is read. The final
 *     summary is printed again after the terminal has been restored.
 * notes:
 *     The routines are UNPROTOTYPED on purpose - no DEC header name
 *     is gambled on - and each call passes exactly the documented
 *     arguments: trailing optional arguments are omitted, and a
 *     literal 0 argument entry supplies an omitted INTERMEDIATE
 *     argument (the pasteboard's output-device descriptor here).
 *     The keyboard is a separate SMG object from the pasteboard.
 *     On-display lines are flushed with the END/BEGIN update pair,
 *     so nothing waits for a later event. Build and run on the VAX:
 *         $ CC VMSPROBE
 *         $ LINK VMSPROBE,TS.OPT/OPTIONS
 *         $ RUN VMSPROBE
 * ####################################################################### */

#include <stdio.h>
#include <string.h>
#include <descrip.h>
#include <iodef.h>
#include <ttdef.h>
#include <tt2def.h>

/* The CLI control-character mask bits: the documented values (see
 * io_vms.c for the full note - the probe deliberately duplicates the
 * terminal configuration, since it does not link TextStar's
 * objects). */
#ifndef LIB$M_CLI_CTRLT
# define LIB$M_CLI_CTRLT	0x00100000UL
#endif
#ifndef LIB$M_CLI_CTRLY
# define LIB$M_CLI_CTRLY	0x02000000UL
#endif

extern int smg$create_pasteboard ();
extern int smg$create_virtual_keyboard ();
extern int smg$create_virtual_display ();
extern int smg$paste_virtual_display ();
extern int smg$put_chars ();
extern int smg$set_cursor_abs ();
extern int smg$read_keystroke ();
extern int smg$begin_pasteboard_update ();
extern int smg$end_pasteboard_update ();
extern int smg$delete_virtual_display ();
extern int smg$delete_pasteboard ();
extern int smg$delete_virtual_keyboard ();
extern int sys$assign ();
extern int sys$qiow ();
extern int sys$dassgn ();
extern int lib$disable_ctrl ();
extern int lib$enable_ctrl ();

#define PROBE_KEYS	32
#define KEY_PER_ROW	6
#define SWEEP_ROW	13

static void probe_line (unsigned long *pb, unsigned long *dsp,
	int row, int col, char *text);
static void probe_flush (unsigned long *pb);

/* #######################################################################
 * static void probe_line (unsigned long *pb, unsigned long *dsp,
 *     int row, int col, char *text)
 * purpose:
 *     Write one report line onto the probe display and flush it to
 *     the terminal immediately (END releases the batch, BEGIN
 *     re-defers), so the operator sees every result the moment it
 *     exists.
 * returns:
 *     Nothing.
 * parameters:
 *     unsigned long *pb: the pasteboard id.
 *     unsigned long *dsp: the probe display id.
 *     int row, int col: 1-based display coordinates.
 *     char *text: the line (NUL-terminated).
 * notes:
 *     The visible line is the check: the put's own condition value
 *     is not reported separately.
 * ####################################################################### */
static void probe_line (unsigned long *pb, unsigned long *dsp,
	int row, int col, char *text)
{
	static struct dsc$descriptor_s d;
	unsigned long	r;
	unsigned long	c;

	d.dsc$w_length = (unsigned short) strlen (text);
	d.dsc$b_dtype = DSC$K_DTYPE_T;
	d.dsc$b_class = DSC$K_CLASS_S;
	d.dsc$a_pointer = text;
	r = (unsigned long) row;
	c = (unsigned long) col;
	smg$put_chars (dsp, &d, &r, &c, 0, 0, 0, 0);
	probe_flush (pb);
}
/* #######################################################################
 * static void probe_flush (unsigned long *pb)
 * purpose:
 *     Output everything buffered on the pasteboard now, and re-defer
 *     (END releases the accumulated output, BEGIN re-opens the
 *     batch).
 * returns:
 *     Nothing.
 * parameters:
 *     unsigned long *pb: the pasteboard id.
 * ####################################################################### */
static void probe_flush (unsigned long *pb)
{
	smg$end_pasteboard_update (pb);
	smg$begin_pasteboard_update (pb);
}

int main (void)
{
	$DESCRIPTOR (ttdev, "SYS$COMMAND:");
	unsigned short	iosb[4];
	unsigned long	tt_saved[5];
	unsigned long	newmode[5];
	unsigned long	ctrl_saved;
	unsigned long	keys[PROBE_KEYS];
	unsigned long	t1;
	unsigned long	t2;
	unsigned long	t3;
	unsigned long	t4;
	unsigned long	t5;
	unsigned long	t6;
	unsigned long	t7;
	unsigned long	s1;	unsigned long	s2;
	unsigned long	s3;
	unsigned long	s4;
	unsigned long	s5;
	unsigned long	s6;
	unsigned long	s8;
	unsigned long	s9;
	unsigned long	s10;
	unsigned long	w1;
	unsigned long	w2;
	unsigned long	w3;
	unsigned long	pb;
	unsigned long	kbd;
	unsigned long	dsp;
	unsigned long	rows;
	unsigned long	cols;
	unsigned long	row;
	unsigned long	col;
	unsigned short	tt_chan;
	unsigned short	term;
	unsigned long	mask;
	char		line[96];
	int		kbd_ok;
	int		tt_modified;
	int		ctrl_disabled;
	int		nkeys;
	int		i;

	pb = 0;
	kbd = 0;
	dsp = 0;
	rows = 0;
	cols = 0;
	row = 1;
	col = 1;
	term = 0;
	tt_chan = 0;
	kbd_ok = 0;
	tt_modified = 0;
	ctrl_disabled = 0;
	nkeys = 0;
	s1 = s2 = s3 = s4 = s5 = s6 = s8 = s9 = s10 = 0;
	w1 = w2 = w3 = 0;
	t1 = t2 = t3 = t4 = t5 = t6 = t7 = 0;

	/* Phase A - the terminal configuration, reported immediately
	 * (SMG does not own the screen yet, printf is safe here). */
	t1 = sys$assign (&ttdev, &tt_chan, 0, 0);
	printf ("terminal assign        status %08X\n", (unsigned int) t1);
	if (t1 & 1)
	{
		t2 = sys$qiow (0, tt_chan, IO$_SENSEMODE, iosb, 0, 0,
			tt_saved, sizeof (tt_saved), 0, 0, 0, 0);
		printf ("terminal sense         status %08X\n",
			(unsigned int) t2);
		if ((t2 & 1) && (iosb[0] & 1))
		{
			mask = LIB$M_CLI_CTRLT | LIB$M_CLI_CTRLY;
			t3 = lib$disable_ctrl (&mask, &ctrl_saved);
			printf ("cli ctrl disable       status %08X\n",
				(unsigned int) t3);
			if (t3 & 1)
			{
				ctrl_disabled = 1;
				for (i = 0; i < 5; i++)
				{
					newmode[i] = tt_saved[i];
				}
				newmode[0] &= ~TT$M_TTSYNC;
				newmode[1] |= TT2$M_PASTHRU;
				t4 = sys$qiow (0, tt_chan, IO$_SETMODE, iosb, 0, 0,
					newmode, sizeof (newmode), 0, 0, 0, 0);
				printf ("terminal raw (setmode) status %08X\n",
					(unsigned int) t4);
				if ((t4 & 1) && (iosb[0] & 1))
				{
					tt_modified = 1;
				}
			}
		}
	}

	/* Phase B - the SMG ladder, reported on the display. */
	s1 = smg$create_pasteboard (&pb, 0, &rows, &cols);
	if (s1 & 1)
	{
		s2 = smg$create_virtual_keyboard (&kbd);
		if (s2 & 1)
		{
			kbd_ok = 1;
		}
		s3 = smg$create_virtual_display (&rows, &cols, &dsp);
		if (s3 & 1)
		{
			s4 = smg$paste_virtual_display (&dsp, &pb, &row, &col);
			if (s4 & 1)
			{
				smg$begin_pasteboard_update (&pb);
				probe_line (&pb, &dsp, 1, 1, "TextStar SMG probe");
				sprintf (line, "terminal assign        status %08X",
					(unsigned int) t1);
				probe_line (&pb, &dsp, 2, 1, line);
				sprintf (line, "terminal sense         status %08X",
					(unsigned int) t2);
				probe_line (&pb, &dsp, 3, 1, line);
				sprintf (line, "cli ctrl disable       status %08X",
					(unsigned int) t3);
				probe_line (&pb, &dsp, 4, 1, line);
				sprintf (line, "terminal raw (setmode) status %08X",
					(unsigned int) t4);
				probe_line (&pb, &dsp, 5, 1, line);
				sprintf (line, "1 create_pasteboard    status %08X  (pb %d, size %dx%d)",
					(unsigned int) s1, (unsigned int) pb,
					(int) rows, (int) cols);
				probe_line (&pb, &dsp, 6, 1, line);
				sprintf (line, "2 create_keyboard      status %08X  (kbd %d)",
					(unsigned int) s2, (unsigned int) kbd);
				probe_line (&pb, &dsp, 7, 1, line);
				sprintf (line, "3 create_display       status %08X  (id %d)",
					(unsigned int) s3, (unsigned int) dsp);
				probe_line (&pb, &dsp, 8, 1, line);
				sprintf (line, "4 paste_display        status %08X",
					(unsigned int) s4);
				probe_line (&pb, &dsp, 9, 1, line);
				sprintf (line, "5 put_chars            status %08X",
					(unsigned int) s5);
				probe_line (&pb, &dsp, 10, 1, line);
				row = SWEEP_ROW;
				col = 1;
				s6 = smg$set_cursor_abs (&dsp, &row, &col);
				sprintf (line, "6 set_cursor_abs       status %08X",
					(unsigned int) s6);
				probe_line (&pb, &dsp, 11, 1, line);
				probe_line (&pb, &dsp, 12, 1,
					"SWEEP: press the Ctrl keys; ESC ends");
			}
		}
	}

	/* Phase C - the control-key sweep: every key's code appears on
	 * the display the moment it is read. */
	if (s4 & 1)
	{
		while (nkeys < PROBE_KEYS)
		{
			term = 0;
			w3 = smg$read_keystroke (&kbd, &term);
			if (!(w3 & 1))
			{
				break;
			}
			keys[nkeys] = term;
			row = SWEEP_ROW + nkeys / KEY_PER_ROW;
			col = 1 + (nkeys % KEY_PER_ROW) * 12;
			sprintf (line, "%04X", (unsigned int) term);
			probe_line (&pb, &dsp, row, col, line);
			nkeys++;
			if (term == 0x1B)
			{
				break;
			}
		}
		if (s4 & 1)
		{
			row = SWEEP_ROW + nkeys / KEY_PER_ROW + 1;
			col = 1;
			probe_line (&pb, &dsp, row, col, "sweep done");
		}
	}

	/* Teardown: SMG first, then the original terminal configuration. */
	if (dsp != 0)
	{
		s8 = smg$delete_virtual_display (&dsp);
	}
	if (kbd_ok)
	{
		s9 = smg$delete_virtual_keyboard (&kbd);
	}
	s10 = smg$delete_pasteboard (&pb);
	if (tt_modified)
	{
		t5 = sys$qiow (0, tt_chan, IO$_SETMODE, iosb, 0, 0,
			tt_saved, sizeof (tt_saved), 0, 0, 0, 0);
		tt_modified = 0;
	}
	if (ctrl_disabled)
	{
		t6 = lib$enable_ctrl (&ctrl_saved, 0);
		ctrl_disabled = 0;
	}
	if (tt_chan != 0)
	{
		t7 = sys$dassgn (tt_chan);
		tt_chan = 0;
	}

	/* The durable record, on the restored terminal. */
	printf ("terminal assign        status %08X\n", (unsigned int) t1);
	printf ("terminal sense         status %08X\n", (unsigned int) t2);
	printf ("cli ctrl disable       status %08X\n", (unsigned int) t3);
	printf ("terminal raw (setmode) status %08X\n", (unsigned int) t4);
	printf ("1  create_pasteboard   status %08X  (pb %d, size %dx%d)\n",
		(unsigned int) s1, (unsigned int) pb, (int) rows, (int) cols);
	printf ("2  create_keyboard     status %08X  (kbd %d)\n",
		(unsigned int) s2, (unsigned int) kbd);
	printf ("3  create_display      status %08X  (id %d)\n",
		(unsigned int) s3, (unsigned int) dsp);
	printf ("4  paste_display       status %08X\n", (unsigned int) s4);
	printf ("5  put_chars           status %08X\n", (unsigned int) s5);
	printf ("6  set_cursor_abs      status %08X\n", (unsigned int) s6);
	printf ("   sweep put/cursor    status %08X / %08X\n",
		(unsigned int) w1, (unsigned int) w2);
	printf ("   sweep read          status %08X\n", (unsigned int) w3);
	printf ("7  delete_display      status %08X\n", (unsigned int) s8);
	printf ("8  delete_keyboard     status %08X\n", (unsigned int) s9);
	printf ("9  delete_pasteboard   status %08X\n", (unsigned int) s10);
	printf ("terminal restore       status %08X\n", (unsigned int) t5);
	printf ("cli ctrl restore       status %08X\n", (unsigned int) t6);
	printf ("terminal deassign      status %08X\n", (unsigned int) t7);
	printf ("keys seen (%d, %04X ends the sweep):\n",
		nkeys, 0x1B);
	for (i = 0; i < nkeys; i++)
	{
		printf ("  key %2d: %04X\n", i + 1, (unsigned int) keys[i]);
	}
	return (0);
}
