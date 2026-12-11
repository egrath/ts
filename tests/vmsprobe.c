/* #######################################################################
 * vmsprobe.c - TextStar's VMS instrument: a minimal SMG ladder.
 * purpose:
 *     Isolate pasteboard/keyboard/display failures the backend sees
 *     at startup. Every SMG step runs ALONE with nothing of TextStar
 *     in between, each step is skipped when a step it depends on
 *     failed, and all condition values are printed in one report
 *     after the terminal has been restored - the dying STEP names
 *     the problem without guesswork.
 * notes:
 *     The routines are UNPROTOTYPED on purpose - no DEC header name
 *     is gambled on - and each call passes exactly the documented
 *     arguments: trailing optional arguments are omitted, and a
 *     literal 0 argument entry supplies an omitted INTERMEDIATE
 *     argument (the pasteboard's output-device descriptor here).
 *     The keyboard is a separate SMG object from the pasteboard.
 *     Build and run on the VAX:
 *         $ CC VMSPROBE
 *         $ LINK VMSPROBE,TS.OPT/OPTIONS
 *         $ RUN VMSPROBE
 * ####################################################################### */

#include <stdio.h>
#include <descrip.h>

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

int main (void)
{
	$DESCRIPTOR (msg, "TextStar SMG probe - press a key");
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
	unsigned long	pb;
	unsigned long	kbd;
	unsigned long	dsp;
	unsigned long	rows;
	unsigned long	cols;
	unsigned long	row;
	unsigned long	col;
	unsigned short	term;

	pb = 0;
	kbd = 0;
	dsp = 0;
	rows = 0;
	cols = 0;
	row = 1;
	col = 1;
	term = 0;

	s1 = smg$create_pasteboard (&pb, 0, &rows, &cols);
	s2 = s3 = s4 = s5 = s6 = s7 = s8 = s9 = s10 = 0;
	if (s1 & 1)
	{
		s2 = smg$create_virtual_keyboard (&kbd);
		if (s2 & 1)
		{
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
		if (s2 & 1)
		{
			s7 = smg$read_keystroke (&kbd, &term);
		}
		if (dsp != 0)
		{
			s8 = smg$delete_virtual_display (&dsp);
		}
		if (kbd != 0)
		{
			s9 = smg$delete_virtual_keyboard (&kbd);
		}
		s10 = smg$delete_pasteboard (&pb);
	}

	printf ("1  create_pasteboard   status %08X  (pb %d, size %dx%d)\n",
		(unsigned int) s1, (unsigned int) pb, (int) rows, (int) cols);
	printf ("2  create_keyboard     status %08X  (kbd %d)\n",
		(unsigned int) s2, (unsigned int) kbd);
	printf ("3  create_display      status %08X  (id %d)\n",
		(unsigned int) s3, (unsigned int) dsp);
	printf ("4  paste_display       status %08X\n", (unsigned int) s4);
	printf ("5  put_chars           status %08X\n", (unsigned int) s5);
	printf ("6  set_cursor_abs      status %08X\n", (unsigned int) s6);
	printf ("7  read_keystroke      status %08X  (key %04X)\n",
		(unsigned int) s7, (unsigned int) term);
	printf ("8  delete_display      status %08X\n", (unsigned int) s8);
	printf ("9  delete_keyboard     status %08X\n", (unsigned int) s9);
	printf ("10 delete_pasteboard   status %08X\n", (unsigned int) s10);
	return (0);
}
