/* #######################################################################
 * vmsprobe.c - TextStar's VMS instrument: a minimal SMG ladder.
 * purpose:
 *     Isolate the pasteboard failure the backend sees at startup.
 *     Every SMG step runs ALONE with nothing of TextStar in between,
 *     and all condition values are printed in one report after the
 *     terminal is restored - the dying STEP names the problem (the
 *     SMG image, the terminal, or the calling convention) without
 *     guesswork.
 * notes:
 *     The routines are UNPROTOTYPED on purpose - no DEC header name
 *     is gambled on - and every call passes the FULL documented
 *     argument list with 0 for an omitted optional argument. Per the
 *     VMS calling convention an argument list entry of 0 means
 *     "absent" and a callee ignores extra entries, so a generous
 *     list is safe even where the exact arity is unconfirmed. A step
 *     after the first failure prints 00000000 (not executed).
 *     Build and run on the VAX:
 *         $ CC VMSPROBE
 *         $ LINK VMSPROBE,TS.OPT/OPTIONS
 *         $ RUN VMSPROBE
 * ####################################################################### */

#include <stdio.h>
#include <descrip.h>

extern int smg$create_pasteboard ();
extern int smg$create_virtual_display ();
extern int smg$paste_virtual_display ();
extern int smg$put_chars ();
extern int smg$set_cursor_abs ();
extern int smg$read_keystroke ();
extern int smg$delete_virtual_display ();
extern int smg$delete_pasteboard ();

int main (void)
{
	$DESCRIPTOR (msg, "TextStar SMG probe - press a key");
	int	s1;
	int	s2;
	int	s3;
	int	s4;
	int	s5;
	int	s6;
	int	s7;
	int	s8;
	int	pb;
	int	dsp;
	int	rows;
	int	cols;
	int	row;
	int	col;
	int	term;

	pb = 0;
	dsp = 0;
	rows = 0;
	cols = 0;
	row = 1;
	col = 1;
	term = 0;

	s1 = smg$create_pasteboard (&pb, &rows, &cols, 0, 0, 0, 0);
	s2 = s3 = s4 = s5 = s6 = s7 = s8 = 0;
	if (s1 & 1)
	{
		s2 = smg$create_virtual_display (&rows, &cols, &dsp, 0, 0, 0);
		if (s2 & 1)
		{
			s3 = smg$paste_virtual_display (&dsp, &pb, &row, &col);
			if (s3 & 1)
			{
				s4 = smg$put_chars (&dsp, &msg, 0, &row, &col,
					0, 0, 0, 0);
				row = 2;
				col = 1;
				s5 = smg$set_cursor_abs (&dsp, &row, &col);
			}
		}
		s6 = smg$read_keystroke (&pb, &term, 0, 0, 0, 0, 0, 0, 0, 0);
		if (dsp != 0)
		{
			s7 = smg$delete_virtual_display (&dsp);
		}
		s8 = smg$delete_pasteboard (&pb, 0);
	}

	printf ("1 create_pasteboard   status %08X  (pb %d, size %dx%d)\n",
		s1, pb, rows, cols);
	printf ("2 create_display      status %08X  (id %d)\n", s2, dsp);
	printf ("3 paste_display       status %08X\n", s3);
	printf ("4 put_chars           status %08X\n", s4);
	printf ("5 set_cursor_abs      status %08X\n", s5);
	printf ("6 read_keystroke      status %08X  (key %04X)\n", s6, term);
	printf ("7 delete_display      status %08X\n", s7);
	printf ("8 delete_pasteboard   status %08X\n", s8);
	return (0);
}
