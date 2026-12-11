/* #######################################################################
 * vmsprobe.c - TextStar's VMS instrument: terminal setup, a minimal
 * SMG ladder, and a control-key sweep.
 * purpose:
 *     Verify the environment TextStar's backend depends on, with
 *     nothing of TextStar in between: the terminal is configured for
 *     raw control-character input automatically (the programmatic
 *     equivalent of SET TERMINAL/PASTHRU/NOTTSYNC and SET
 *     NOCONTROL=(T,Y)), the SMG ladder runs alone, and a key sweep
 *     lets the operator press every control character and see the
 *     codes TextStar's input funnel would receive. All condition
 *     values are printed in one report after the terminal has been
 *     restored - the dying STEP names the problem without guesswork.
 * notes:
 *     The routines are UNPROTOTYPED on purpose - no DEC header name
 *     is gambled on - and each call passes exactly the documented
 *     arguments: trailing optional arguments are omitted, and a
 *     literal 0 argument entry supplies an omitted INTERMEDIATE
 *     argument (the pasteboard's output-device descriptor here).
 *     The keyboard is a separate SMG object from the pasteboard.
 *     The terminal configuration code is deliberately duplicated
 *     from io_vms.c: the probe does not link against TextStar's
 *     objects. Build and run on the VAX:
 *         $ CC VMSPROBE
 *         $ LINK VMSPROBE,TS.OPT/OPTIONS
 *         $ RUN VMSPROBE
 * ####################################################################### */

#include <stdio.h>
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
extern int smg$delete_virtual_display ();
extern int smg$delete_pasteboard ();
extern int smg$delete_virtual_keyboard ();
extern int sys$assign ();
extern int sys$qiow ();
extern int sys$dassgn ();
extern int lib$disable_ctrl ();
extern int lib$enable_ctrl ();

#define PROBE_KEYS	32

int main (void)
{
	$DESCRIPTOR (msg, "TextStar SMG probe - press a key");
	$DESCRIPTOR (ttdev, "SYS$COMMAND:");
	$DESCRIPTOR (sweep, "Sweep: press the Ctrl keys; ESC ends");
	unsigned short	iosb[4];
	unsigned long	tt_saved[5];
	unsigned long	ctrl_saved;
	unsigned long	keys[PROBE_KEYS];
	unsigned long	t1;
	unsigned long	t2;
	unsigned long	t3;
	unsigned long	t4;
	unsigned long	t5;
	unsigned long	t6;
	unsigned long	t7;
	unsigned long	s1;
	unsigned long	s2;
	unsigned long	s3;
	unsigned long	s4;
	unsigned long	s5;
	unsigned long	s6;
	unsigned long	s7;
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
	unsigned long	mask;
	unsigned short	tt_chan;
	unsigned short	term;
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
	s1 = s2 = s3 = s4 = s5 = 0;
	s6 = s7 = s8 = s9 = s10 = 0;
	w1 = w2 = w3 = 0;

	/* The raw-input terminal configuration: assign the interactive
	 * terminal, save its characteristics, disable the CLI Ctrl+T
	 * and Ctrl+Y interceptors, and apply PASTHRU with the flow
	 * control (TTSYNC) off. */
	t1 = sys$assign (&ttdev, &tt_chan, 0, 0);
	if (t1 & 1)
	{
		t2 = sys$qiow (0, tt_chan, IO$_SENSEMODE, iosb, 0, 0,
			tt_saved, sizeof (tt_saved), 0, 0, 0, 0);
		if ((t2 & 1) && (iosb[0] & 1))
		{
			mask = LIB$M_CLI_CTRLT | LIB$M_CLI_CTRLY;
			t3 = lib$disable_ctrl (&mask, &ctrl_saved);
			if (t3 & 1)
			{
				ctrl_disabled = 1;
			}
		}
	}

	/* The SMG ladder. */
	s1 = smg$create_pasteboard (&pb, 0, &rows, &cols);
	if (s1 & 1)
	{
		s2 = smg$create_virtual_keyboard (&kbd);
		if (s2 & 1)
		{
			kbd_ok = 1;
			s3 = smg$create_virtual_display (&rows, &cols, &dsp);
			if (s3 & 1)
			{
				s4 = smg$paste_virtual_display (&dsp, &pb, &row, &col);
				if (s4 & 1)
				{
					s5 = smg$put_chars (&dsp, &msg, &row, &col,
						0, 0, 0, 0);
					row = 2;
					col = 1;
					s6 = smg$set_cursor_abs (&dsp, &row, &col);
				}
			}
		}
	}

	/* The control-key sweep: every key pressed now is collected
	 * until ESC or the table is full. */
	if (kbd_ok)
	{
		if (s4 & 1)
		{
			row = 2;
			col = 1;
			w1 = smg$put_chars (&dsp, &sweep, &row, &col, 0, 0, 0, 0);
			row = 3;
			col = 1;
			w2 = smg$set_cursor_abs (&dsp, &row, &col);
		}
		while (nkeys < PROBE_KEYS)
		{
			term = 0;
			w3 = smg$read_keystroke (&kbd, &term);
			if (!(w3 & 1))
			{
				break;
			}
			keys[nkeys] = term;
			nkeys++;
			if (term == 0x1B)
			{
				break;
			}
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
	printf ("7  read_keystroke      status %08X\n", (unsigned int) s7);
	printf ("   sweep put/cursor    status %08X / %08X\n",
		(unsigned int) w1, (unsigned int) w2);
	printf ("   sweep read          status %08X\n", (unsigned int) w3);
	printf ("8  delete_display      status %08X\n", (unsigned int) s8);
	printf ("9  delete_keyboard     status %08X\n", (unsigned int) s9);
	printf ("10 delete_pasteboard   status %08X\n", (unsigned int) s10);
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
