/* #######################################################################
 * vmsprobe.c - TextStar's VMS instrument: terminal configuration
 * with read-back verification, a minimal SMG ladder, an overlay
 * test, and a control-key sweep - reported AS IT HAPPENS.
 * purpose:
 *     Verify the environment TextStar's backend depends on, with
 *     nothing of TextStar in between. The terminal is configured for
 *     raw control-character input automatically (the programmatic
 *     equivalent of SET TERMINAL/PASTHRU/NOTTSYNC and SET
 *     NOCONTROL=(T,Y)), every configuration step is verified by
 *     reading the characteristics back, the overlay sequence
 *     (paste/unpaste, batched and unbatched) is exercised with the
 *     screen visible, and the control-key sweep echoes every pressed
 *     key's code the moment it is read. The final summary is printed
 *     again after the terminal has been restored.
 * notes:
 *     The routines are UNPROTOTYPED on purpose - no DEC header name
 *     is gambled on - and each call passes exactly the documented
 *     arguments: trailing optional arguments are omitted, and a
 *     literal 0 argument entry supplies an omitted INTERMEDIATE
 *     argument (the pasteboard's output-device descriptor here).
 *     The keyboard is a separate SMG object from the pasteboard.
 *     The terminal characteristics buffer is the 12-byte VAX/VMS
 *     terminal layout: longword 0 = device class, device type, page
 *     width (never modified); longword 1 = the basic characteristics
 *     (TT$M_*, including TTSYNC); longword 2 = the extended
 *     characteristics (TT2$M_*, including PASTHRU). Every
 *     modification is followed by a SENSEMODE read-back, so the
 *     report shows ACTUAL values, not assumed ones. On-display lines
 *     are written without update batching (immediate, independently
 *     observable operations for diagnostics). The RAW-BYTE LADDER
 *     runs before SMG comes up: the backend's raw characteristics
 *     applied on the probe's own channel, then one-byte reads with
 *     every byte printed as it arrives - the state DCL and EDT
 *     never test, and the layer below SMG's keystroke parser. The
 *     SMG$K_TRM_ vocabulary is reported as compiled (the target's
 *     real smgdef.h values - the stub headers carry placeholders).
 *     The keyboard sweep is count-based: exactly PROBE_KEYS
 *     keystrokes are collected, so no key value can end it early; a
 *     FAILED READ IS RECORDED - its status painted at the slot, the
 *     sweep continues - a failed read is itself a finding (the
 *     Ctrl+Z convention), and the FIRST failure also triggers the
 *     KEYBOARD-RECOVERY TEST: the virtual keyboard is deleted and
 *     re-created (the backend fix's mechanism), the keys after it
 *     showing whether the fresh keyboard clears the latch. Build and
 *     run on the VAX:
 *         $ CC VMSPROBE
 *         $ LINK VMSPROBE,TS.OPT/OPTIONS
 *         $ RUN VMSPROBE
 * ####################################################################### */

#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <descrip.h>
#include <ssdef.h>
#include <iodef.h>
#include <ttdef.h>
#include <tt2def.h>
#include <dvidef.h>
#include <smgdef.h>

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

/* The documented "unrecognized terminator" condition - the 'e' key's
 * sweep result (0000) is suspected to be exactly it. The fallback
 * value means "not in this smgdef.h" (the io_vms.c pattern for
 * codes not certain to exist on 5.5). */
#ifndef SMG$K_TRM_UNKNOWN
# define SMG$K_TRM_UNKNOWN	0xFFFFUL
#endif

extern int smg$create_pasteboard ();
extern int smg$create_virtual_keyboard ();
extern int smg$create_virtual_display ();
extern int smg$paste_virtual_display ();
extern int smg$unpaste_virtual_display ();
extern int smg$put_chars ();
extern int smg$set_cursor_abs ();
extern int smg$read_keystroke ();
extern int smg$begin_pasteboard_update ();
extern int smg$end_pasteboard_update ();
extern int smg$delete_virtual_display ();
extern int smg$erase_display ();
extern int smg$delete_pasteboard ();
extern int smg$delete_virtual_keyboard ();
extern int sys$assign ();
extern int sys$qiow ();
extern int sys$getdviw ();
extern int sys$dassgn ();
extern int lib$disable_ctrl ();
extern int lib$enable_ctrl ();

#define PROBE_KEYS	32
#define KEY_PER_ROW	6
#define SWEEP_ROW	17
#define LADDER_BYTES	16

static void probe_line (unsigned long *dsp, int row, int col,
	char *text);
static unsigned long tt_sense (unsigned short chan, unsigned long *buf);
static unsigned long tt_setmode (unsigned short chan, unsigned long *buf);
static void tt_state (char *buf, char *label, unsigned long *mode);
static unsigned long tt_read1 (unsigned short chan, unsigned char *b);
static void trm_report (void);

/* #######################################################################
 * static void probe_line (unsigned long *dsp, int row, int col,
 *     char *text)
 * purpose:
 *     Write one report line onto the probe display. The probe does
 *     not use update batching: SMG$PUT_CHARS without a batch is
 *     immediately observable, which is exactly what a diagnostic
 *     wants - each operation stands on its own.
 * returns:
 *     Nothing.
 * parameters:
 *     unsigned long *dsp: the probe display id.
 *     int row, int col: 1-based display coordinates.
 *     char *text: the line (NUL-terminated).
 * notes:
 *     The visible line is the check: the put's own condition value
 *     is not reported separately.
 * ####################################################################### */
static void probe_line (unsigned long *dsp, int row, int col,
	char *text)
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
}
static char	pcell;			/* the per-cell paint's byte */
static struct dsc$descriptor_s pcelld;

/* #######################################################################
 * static unsigned long probe_cell (unsigned long *dsp, int row,
 *     int col, char ch)
 * purpose:
 *     Write ONE character at one display cell - TextStar's actual
 *     paint granularity (the backend's put_text writes single
 *     characters through smg$put_chars; the row-string probe_line
 *     cannot reproduce that call pattern).
 * returns:
 *     The smg$put_chars condition value.
 * parameters:
 *     unsigned long *dsp: the probe display id.
 *     int row, int col: 1-based display coordinates.
 *     char ch: the character.
 * ####################################################################### */
static unsigned long probe_cell (unsigned long *dsp, int row, int col,
	char ch)
{
	unsigned long	r;
	unsigned long	c;

	pcell = ch;
	pcelld.dsc$w_length = 1;
	pcelld.dsc$b_dtype = DSC$K_DTYPE_T;
	pcelld.dsc$b_class = DSC$K_CLASS_S;
	pcelld.dsc$a_pointer = &pcell;
	r = (unsigned long) row;
	c = (unsigned long) col;
	return (smg$put_chars (dsp, &pcelld, &r, &c, 0, 0, 0, 0));
}
/* #######################################################################
 * static unsigned long tt_sense (unsigned short chan, unsigned long *buf)
 * purpose:
 *     Read the terminal characteristics (IO$_SENSEMODE) into buf:
 *     three longwords, 12 bytes.
 * returns:
 *     SS$_NORMAL on success (service status and IOSB completion both
 *     checked), the failing condition value otherwise.
 * parameters:
 *     unsigned short chan: the terminal I/O channel.
 *     unsigned long *buf: the 3-longword characteristics buffer.
 * notes:
 *     The IOSB is initialized before the operation, per the work
 *     order: a successful immediate return is not proof that the
 *     driver completed the request.
 * ####################################################################### */
static unsigned long tt_sense (unsigned short chan, unsigned long *buf)
{
	unsigned short	iosb[4];
	unsigned long	status;

	iosb[0] = iosb[1] = iosb[2] = iosb[3] = 0;
	status = sys$qiow (0, chan, IO$_SENSEMODE, iosb, 0, 0,
		buf, 12, 0, 0, 0, 0);
	if (!(status & 1))
	{
		return (status);
	}
	if (!(iosb[0] & 1))
	{
		return ((unsigned long) iosb[0]);
	}
	return (SS$_NORMAL);
}
/* #######################################################################
 * static unsigned long tt_setmode (unsigned short chan, unsigned long *buf)
 * purpose:
 *     Apply a 12-byte terminal characteristics buffer (IO$_SETMODE).
 * returns:
 *     SS$_NORMAL on success (service status and IOSB completion both
 *     checked), the failing condition value otherwise.
 * parameters:
 *     unsigned short chan: the terminal I/O channel.
 *     unsigned long *buf: the 3-longword characteristics buffer.
 * notes:
 *     The IOSB is initialized before the operation.
 * ####################################################################### */
static unsigned long tt_setmode (unsigned short chan, unsigned long *buf)
{
	unsigned short	iosb[4];
	unsigned long	status;

	iosb[0] = iosb[1] = iosb[2] = iosb[3] = 0;
	status = sys$qiow (0, chan, IO$_SETMODE, iosb, 0, 0,
		buf, 12, 0, 0, 0, 0);
	if (!(status & 1))
	{
		return (status);
	}
	if (!(iosb[0] & 1))
	{
		return ((unsigned long) iosb[0]);
	}
	return (SS$_NORMAL);
}
/* #######################################################################
 * static void tt_state (char *buf, char *label, unsigned long *mode)
 * purpose:
 *     Build one checkpoint line: the label plus the ACTUAL effective
 *     PASTHRU and TTSYNC settings of the given characteristics
 *     (read from the buffer, not assumed).
 * returns:
 *     Nothing; the line is written into buf.
 * parameters:
 *     char *buf: the output buffer (sized for a report line).
 *     char *label: the checkpoint label.
 *     unsigned long *mode: the characteristics to report.
 * ####################################################################### */
static void tt_state (char *buf, char *label, unsigned long *mode)
{
	sprintf (buf, "%s  PASTHRU=%s TTSYNC=%s", label,
		((mode[2] & TT2$M_PASTHRU) != 0) ? "ON" : "OFF",
		((mode[1] & TT$M_TTSYNC) != 0) ? "ON" : "OFF");
}
/* #######################################################################
 * static unsigned long tt_read1 (unsigned short chan, unsigned char *b)
 * purpose:
 *     Read ONE raw byte from the terminal below SMG (a single-byte
 *     IO$_READVBLK) - the raw ladder's rung.
 * returns:
 *     SS$_NORMAL on success (service status and IOSB completion both
 *     checked), the failing condition value otherwise. The byte lands
 *     in *b only on success.
 * parameters:
 *     unsigned short chan: the terminal I/O channel.
 *     unsigned char *b: the byte read.
 * notes:
 *     The IOSB is initialized before the operation, per the work
 *     order. The caller prints both the status and the byte: a read
 *     that fails (the documented Ctrl+Z convention) is itself a
 *     finding.
 * ####################################################################### */
static unsigned long tt_read1 (unsigned short chan, unsigned char *b)
{
	unsigned short	iosb[4];
	unsigned long	status;

	iosb[0] = iosb[1] = iosb[2] = iosb[3] = 0;
	status = sys$qiow (0, chan, IO$_READVBLK, iosb, 0, 0,
		b, 1, 0, 0, 0, 0);
	if (!(status & 1))
	{
		return (status);
	}
	if (!(iosb[0] & 1))
	{
		return ((unsigned long) iosb[0]);
	}
	return (SS$_NORMAL);
}
/* #######################################################################
 * static void trm_report (void)
 * purpose:
 *     Print the terminator-code vocabulary AS COMPILED ON THIS
 *     TARGET: the real smgdef.h's SMG$K_TRM_ values - the gate
 *     machine's stub headers carry placeholders, so this report is
 *     what verifies them against reality. SMG$K_TRM_UNKNOWN is the
 *     documented "unrecognized terminator" condition; the 'e' key's
 *     sweep result (0000) is suspected to be exactly it.
 * returns:
 *     Nothing.
 * parameters:
 *     None.
 * notes:
 *     The constants not certain to exist on 5.5 print their absence
 *     instead of a value - the same #ifdef pattern the backend uses.
 *     An UNKNOWN of FFFF means the header did not define it.
 * ####################################################################### */
static void trm_report (void)
{
	printf ("SMG$K_TRM values (this target's smgdef.h):\n");
	printf ("  UNKNOWN  = %04X\n", (unsigned int) SMG$K_TRM_UNKNOWN);
	printf ("  UP       = %04X\n", (unsigned int) SMG$K_TRM_UP);
	printf ("  DOWN     = %04X\n", (unsigned int) SMG$K_TRM_DOWN);
	printf ("  LEFT     = %04X\n", (unsigned int) SMG$K_TRM_LEFT);
	printf ("  RIGHT    = %04X\n", (unsigned int) SMG$K_TRM_RIGHT);
	printf ("  E1       = %04X\n", (unsigned int) SMG$K_TRM_E1);
	printf ("  E2       = %04X\n", (unsigned int) SMG$K_TRM_E2);
	printf ("  E3       = %04X\n", (unsigned int) SMG$K_TRM_E3);
	printf ("  E4       = %04X\n", (unsigned int) SMG$K_TRM_E4);
	printf ("  E5       = %04X\n", (unsigned int) SMG$K_TRM_E5);
	printf ("  E6       = %04X\n", (unsigned int) SMG$K_TRM_E6);
	printf ("  ENTER    = %04X\n", (unsigned int) SMG$K_TRM_ENTER);
#ifdef SMG$K_TRM_DELETE
	printf ("  DELETE   = %04X\n", (unsigned int) SMG$K_TRM_DELETE);
#else
	printf ("  DELETE   = not defined\n");
#endif
	printf ("  PF1      = %04X\n", (unsigned int) SMG$K_TRM_PF1);
	printf ("  KP5      = %04X\n", (unsigned int) SMG$K_TRM_KP5);
#ifdef SMG$K_TRM_TIMEOUT
	printf ("  TIMEOUT  = %04X\n", (unsigned int) SMG$K_TRM_TIMEOUT);
#else
	printf ("  TIMEOUT  = not defined\n");
#endif
}

int main (void)
{
	$DESCRIPTOR (ttdev, "SYS$COMMAND:");
	unsigned short	iosb[4];
	unsigned long	tt_orig[3];	/* chk A: the pristine state	*/
	unsigned long	tt_cur[3];	/* the state per SENSEMODE	*/
	unsigned long	tt_new[3];	/* the requested modification	*/
	unsigned long	tt_actual[3];	/* the state after the raw mode */
	unsigned long	ctrl_saved;
	unsigned long	keys[PROBE_KEYS];
	unsigned long	keycond[PROBE_KEYS];
	unsigned long	lad_val[LADDER_BYTES];	/* the ladder's bytes	*/
	unsigned long	lad_cond[LADDER_BYTES];	/* each read's status	*/
	int		lad_count;		/* bytes actually read	*/
	unsigned long	rec_del;		/* the kbd recovery's	*/
	unsigned long	rec_cre;		/*   delete/create	*/
	int		rec_done;		/* the recovery ran	*/
	unsigned long	chk_pas[6];	/* A..F: PASTHRU effective	*/
	unsigned long	chk_tt[6];	/* A..F: TTSYNC effective	*/
	unsigned long	t1;
	unsigned long	t2;
	unsigned long	t3;
	unsigned long	t4;
	unsigned long	t5;
	unsigned long	t5iosb;
	unsigned long	t6;
	unsigned long	t7;
	unsigned long	t8;
	unsigned long	t9;
	unsigned long	t10;
	unsigned long	s1;
	unsigned long	s2;
	unsigned long	s3;
	unsigned long	s4;
	unsigned long	s8;
	unsigned long	s9;
	unsigned long	s10;
	unsigned long	w3;
	unsigned long	pb;
	unsigned long	kbd;
	unsigned long	dsp;
	unsigned long	rows;
	unsigned long	cols;
	unsigned long	row;
	unsigned long	col;
	unsigned long	status;
	unsigned long	mask;
	unsigned long	ilist[4];
	unsigned long	ov_a;
	unsigned long	ov_b;
	unsigned long	ov_rows;
	unsigned long	one;
	unsigned long	ov_c1;
	unsigned long	lr_status;		/* the load replica's displays */
	unsigned long	lr_ruler;
	unsigned long	lr_edit;
	unsigned long	lr_rows;
	unsigned long	lr_b1;			/* the replica's batch calls */
	unsigned long	lr_b2;
	unsigned long	lr_c1;			/* the replica's creates */
	unsigned long	lr_c2;
	unsigned long	lr_e;			/* the erase, in-batch */
	unsigned long	lr_e2;			/* the erase, unbatched */
	unsigned long	lr_d;			/* the replica's deletes */
	unsigned long	m3;			/* the create matrix's fds */
	unsigned long	m4;
	FILE		*m1;			/* the create matrix's FILEs */
	FILE		*m2;
	FILE		*m3f;
	FILE		*m4f;
	int		m1err;			/* the matrix's write/close */
	int		m1c;
	int		m2err;
	int		m2c;
	int		m3err;
	int		m3c;
	int		m4err;
	int		m4c;
	int		lr_n;			/* the replica's row counter */
	int		ic;			/* the per-cell paint's col */
	int		nc;			/* the paint line's length */
	unsigned long	lr_w;			/* the first failing cell */
	char		blanks[81];		/* the clrtoeol's blank run */
	unsigned short	tt_chan;
	unsigned short	term;
	char		devnam[64];
	unsigned short	devlen;
	char		line[96];
	int		chan_ok;
	int		tt_saved_ok;
	int		tt_modified;
	int		ctrl_disabled;
	int		kbd_ok;
	int		pasted;
	int		nkeys;
	int		cfg_ok;
	int		rest_ok;
	int		i;

	pb = 0;
	kbd = 0;
	dsp = 0;
	rows = 0;
	cols = 0;
	row = 1;
	col = 1;
	status = 0;
	tt_chan = 0;
	term = 0;
	devlen = 0;
	mask = 0;
	chan_ok = 0;
	tt_saved_ok = 0;
	tt_modified = 0;
	ctrl_disabled = 0;
	kbd_ok = 0;
	pasted = 0;
	nkeys = 0;
	cfg_ok = 0;
	rest_ok = 0;
	s1 = s2 = s3 = s4 = s8 = s9 = s10 = 0;
	w3 = 0;
	ov_a = 0;
	ov_b = 0;
	ov_c1 = 0;
	t1 = t2 = t3 = t4 = t5 = t5iosb = t6 = t7 = t8 = t9 = t10 = 0;
	for (i = 0; i < 6; i++)
	{
		chk_pas[i] = 0;
		chk_tt[i] = 0;
	}
	for (i = 0; i < PROBE_KEYS; i++)
	{
		keys[i] = 0;
		keycond[i] = 0;
	}
	lad_count = 0;
	for (i = 0; i < LADDER_BYTES; i++)
	{
		lad_val[i] = 0;
		lad_cond[i] = 0;
	}
	rec_del = 0;
	rec_cre = 0;
	rec_done = 0;
	lr_status = 0;
	lr_ruler = 0;
	lr_edit = 0;
	lr_rows = 0;
	lr_b1 = 0;
	lr_b2 = 0;
	lr_c1 = 0;
	lr_c2 = 0;
	lr_e = 0;
	lr_e2 = 0;
	lr_d = 0;
	m3 = (unsigned long) -1;
	m4 = (unsigned long) -1;
	m1 = (FILE *) NULL;
	m2 = (FILE *) NULL;
	m3f = (FILE *) NULL;
	m4f = (FILE *) NULL;
	m1err = 0;
	m1c = 0;
	m2err = 0;
	m2c = 0;
	m3err = 0;
	m3c = 0;
	m4err = 0;
	m4c = 0;
	lr_w = 1;
	blanks[0] = 0;
	trm_report ();

	/* Step 1: assign the interactive terminal. */
	t1 = sys$assign (&ttdev, &tt_chan, 0, 0);
	chan_ok = ((t1 & 1) != 0);
	printf ("1 assign channel       status %08X\n", (unsigned int) t1);

	/* Step 2: the original characteristics (checkpoint A), and the
	 * resolved device name for the record. */
	if (chan_ok)
	{
		ilist[0] = ((unsigned long) DVI$_DEVNAM << 16) | 64;
		ilist[1] = (unsigned long) devnam;
		ilist[2] = (unsigned long) &devlen;
		ilist[3] = 0;
		memset (iosb, 0, sizeof (iosb));
		status = sys$getdviw (0, tt_chan, 0, ilist, iosb, 0, 0);
		if ((status & 1) && (iosb[0] & 1))
		{
			if (devlen > 63)
			{
				devlen = 63;
			}
			devnam[devlen] = '\0';
		}
		t2 = tt_sense (tt_chan, tt_orig);
		tt_saved_ok = ((t2 & 1) != 0);
		printf ("2 sense original       status %08X\n", (unsigned int) t2);
		if (tt_saved_ok)
		{
			chk_pas[0] = ((tt_orig[2] & TT2$M_PASTHRU) != 0);
			chk_tt[0] = ((tt_orig[1] & TT$M_TTSYNC) != 0);
		}
	}

	/* Step 3: disable the CLI Ctrl+T/Ctrl+Y interceptors. */
	if (chan_ok)
	{
		mask = LIB$M_CLI_CTRLT | LIB$M_CLI_CTRLY;
		t3 = lib$disable_ctrl (&mask, &ctrl_saved);
		ctrl_disabled = ((t3 & 1) != 0);
		printf ("3 cli ctrl disable     status %08X  (requested %08X, previous %08X)\n",
			(unsigned int) t3, (unsigned int) mask,
			(unsigned int) ctrl_saved);
	}

	/* The RAW-BYTE LADDER: the backend's raw characteristics (PASTHRU
	 * on, TTSYNC off) applied on the probe's own channel - the state
	 * DCL and EDT never test, since they read in the driver's normal
	 * mode - then one-byte reads BELOW SMG with every byte printed as
	 * it arrives. The 'e' key works in DCL and EDT on this console:
	 * if the raw byte here is 65 and the SMG sweep still reports 0000
	 * (SMG$K_TRM_UNKNOWN), the transformation is SMG's own parser; if
	 * the byte differs, the console's raw-mode behavior is the
	 * culprit. Press: e, E, a, Ctrl+Z, an arrow key. */
	if (tt_saved_ok)
	{
		unsigned long	lad_cur[3];
		unsigned long	lad_new[3];
		unsigned long	lad_sense;
		unsigned long	lad_set;
		unsigned long	lad_res;
		unsigned char	b;
		int		i;

		lad_sense = tt_sense (tt_chan, lad_cur);
		memcpy (lad_new, lad_cur, sizeof (lad_new));
		lad_new[1] &= ~TT$M_TTSYNC;
		lad_new[2] |= TT2$M_PASTHRU;
		lad_set = tt_setmode (tt_chan, lad_new);
		printf ("raw ladder: sense %08X setmode %08X - press keys now\n",
			(unsigned int) lad_sense, (unsigned int) lad_set);
		printf ("  e, E, a, Ctrl+Z, an arrow key (%d bytes)\n",
			LADDER_BYTES);
		for (i = 0; i < LADDER_BYTES; i++)
		{
			b = 0;
			lad_cond[i] = tt_read1 (tt_chan, &b);
			lad_val[i] = (unsigned long) b;
			lad_count++;
			printf ("  byte %2d: cond %08X  value %02X\n",
				i + 1, (unsigned int) lad_cond[i],
				(unsigned int) lad_val[i]);
		}
		lad_res = tt_setmode (tt_chan, tt_orig);
		printf ("raw ladder: restored %08X\n", (unsigned int) lad_res);
	}

	/* Step 4: the SMG pasteboard. */
	s1 = smg$create_pasteboard (&pb, 0, &rows, &cols);
	printf ("4 create_pasteboard    status %08X  (pb %d, size %dx%d)\n",
		(unsigned int) s1, (unsigned int) pb, (int) rows, (int) cols);

	/* Checkpoint B: the characteristics after the pasteboard creation
	 * (did SMG's initialization change anything?). */
	if ((s1 & 1) && chan_ok)
	{
		t4 = tt_sense (tt_chan, tt_cur);
		if (t4 & 1)
		{
			chk_pas[1] = ((tt_cur[2] & TT2$M_PASTHRU) != 0);
			chk_tt[1] = ((tt_cur[1] & TT$M_TTSYNC) != 0);
		}
	}

	/* Step 5: the virtual keyboard. */
	if (s1 & 1)
	{
		s2 = smg$create_virtual_keyboard (&kbd);
		kbd_ok = ((s2 & 1) != 0);
		printf ("5 create_keyboard      status %08X  (kbd %d)\n",
			(unsigned int) s2, (unsigned int) kbd);
	}

	/* Checkpoint C: the characteristics after the keyboard creation. */
	if ((s2 & 1) && chan_ok)
	{
		t4 = tt_sense (tt_chan, tt_cur);
		if (t4 & 1)
		{
			chk_pas[2] = ((tt_cur[2] & TT2$M_PASTHRU) != 0);
			chk_tt[2] = ((tt_cur[1] & TT$M_TTSYNC) != 0);
		}
	}

	/* The probe display (the report and the sweep echo live here). */
	if (s1 & 1)
	{
		s3 = smg$create_virtual_display (&rows, &cols, &dsp);
		if (s3 & 1)
		{
			row = 1;
			col = 1;
			s4 = smg$paste_virtual_display (&dsp, &pb, &row, &col);
			pasted = ((s3 & 1) && (s4 & 1));
		}
	}

	/* The on-display report: everything collected so far. */
	if (pasted)
	{
		probe_line (&dsp, 1, 1, "TextStar SMG probe");
		sprintf (line, "device: %s", devnam);
		probe_line (&dsp, 2, 1, line);
		sprintf (line, "1 assign channel       status %08X",
			(unsigned int) t1);
		probe_line (&dsp, 3, 1, line);
		sprintf (line, "2 sense original       status %08X",
			(unsigned int) t2);
		probe_line (&dsp, 4, 1, line);
		sprintf (line, "3 cli ctrl disable     status %08X  (req %08X prev %08X)",
			(unsigned int) t3, (unsigned int) mask,
			(unsigned int) ctrl_saved);
		probe_line (&dsp, 5, 1, line);
		sprintf (line, "4 create_pasteboard    status %08X  (pb %d, size %dx%d)",
			(unsigned int) s1, (unsigned int) pb,
			(int) rows, (int) cols);
		probe_line (&dsp, 6, 1, line);
		sprintf (line, "5 create_keyboard      status %08X  (kbd %d)",
			(unsigned int) s2, (unsigned int) kbd);
		probe_line (&dsp, 7, 1, line);
		sprintf (line, "6 create_display       status %08X  (id %d)",
			(unsigned int) s3, (unsigned int) dsp);
		probe_line (&dsp, 8, 1, line);
		sprintf (line, "7 paste_display        status %08X",
			(unsigned int) s4);
		probe_line (&dsp, 9, 1, line);
		tt_state (line, "chk A orig       ", tt_orig);
		probe_line (&dsp, 10, 1, line);
		tt_state (line, "chk B after pb   ", tt_cur);
		probe_line (&dsp, 11, 1, line);
		tt_state (line, "chk C after kbd  ", tt_cur);
		probe_line (&dsp, 12, 1, line);
	}

	/* The overlay test: the SMG equivalent of the prompt overlay, with
	 * the update batch as the variable. Display A stands in for the
	 * edit display, the 1-row display B for the prompt overlay; every
	 * transition pauses for a keystroke so the screen can be
	 * inspected, and every condition value is reported at the end.
	 * The steps: (1) B pastes INSIDE a batch, (2) the batch ends,
	 * (3) B unpastes INSIDE a batch, (4) the batch ends, (5) B pastes
	 * UNBATCHED, (6) B unpastes UNBATCHED - row 1 of A is watched
	 * throughout. */
	if ((s1 & 1) && kbd_ok)
	{
		ov_a = 0;
		ov_b = 0;
		ov_c1 = 0;
		ov_rows = 8;
		one = 1;
		if (smg$create_virtual_display (&ov_rows, &cols, &ov_a) & 1)
		{
			row = 1;
			col = 1;
			if (smg$paste_virtual_display (&ov_a, &pb, &row, &col) & 1)
			{
				probe_line (&ov_a, 1, 1, "A: the edit-text stand-in");
				probe_line (&ov_a, 2, 1, "B (1 row) covers this row through the steps");
				probe_line (&ov_a, 3, 1, "1: B pastes - watch row 1, press a key");
				probe_line (&ov_a, 4, 1, "2: B is DELETED (the reveal) - watch row 1, key");
				probe_line (&ov_a, 5, 1, "3: B is re-created and pasted - watch row 1, key");
				probe_line (&ov_a, 6, 1, "4: B is DELETED again - watch row 1, key");
				one = 1;
				ov_c1 = smg$create_virtual_display (&one, &cols, &ov_b);
				row = 1;
				col = 1;
				if (ov_c1 & 1)
				{
					smg$paste_virtual_display (&ov_b, &pb, &row, &col);
				}
				term = 0;
				smg$read_keystroke (&kbd, &term);
				if (ov_b != 0)
				{
					smg$delete_virtual_display (&ov_b);
					ov_b = 0;
				}
				term = 0;
				smg$read_keystroke (&kbd, &term);
				ov_c1 = smg$create_virtual_display (&one, &cols, &ov_b);
				row = 1;
				col = 1;
				if (ov_c1 & 1)
				{
					smg$paste_virtual_display (&ov_b, &pb, &row, &col);
				}
				term = 0;
				smg$read_keystroke (&kbd, &term);
				if (ov_b != 0)
				{
					smg$delete_virtual_display (&ov_b);
					ov_b = 0;
				}
				term = 0;
				smg$read_keystroke (&kbd, &term);
			}
			if (ov_b != 0)
			{
				smg$delete_virtual_display (&ov_b);
				ov_b = 0;
			}
			smg$delete_virtual_display (&ov_a);
			ov_a = 0;
			printf ("overlay test (B pasted/deleted over A):\n");
			printf ("  the reveal after each delete: see the screen\n");
		}
	}

	/* The batched overlay ladder: the EXACT TS sequence - the update
	 * batch open around every operation, the physical output at each
	 * batch_end, a keystroke pause after each flush so the screen can
	 * be inspected. The steps: (1) A pastes and paints inside the
	 * batch, (2) B (the 1-row prompt overlay) pastes over A's row 1
	 * inside the batch, (3) the echo write lands on B inside the
	 * batch, (4) B is deleted inside the batch (the reveal), (5) the
	 * second session re-creates and pastes B, (6) B is deleted again.
	 * If the batched overlay works here but not in TextStar, the
	 * difference is in TextStar's flow; if it fails here, 5.5's SMG
	 * does not apply structural display operations while a batch is
	 * open and the backend's transitions move outside the batch. */
	if (s1 & 1)
	{
		unsigned long	ov_a;
		unsigned long	ov_b;
		unsigned long	ov_rows;
		unsigned long	one;
		unsigned long	b1;
		unsigned long	c1;
		unsigned long	p1;
		unsigned long	e1;
		unsigned long	b2;
		unsigned long	c2;
		unsigned long	p2;
		unsigned long	e2;
		unsigned long	b3;
		unsigned long	e3;
		unsigned long	b4;
		unsigned long	d1;
		unsigned long	e4;
		unsigned long	b5;
		unsigned long	c3;
		unsigned long	p3;
		unsigned long	e5;
		unsigned long	b6;
		unsigned long	d2;
		unsigned long	e6;

		ov_a = 0;
		ov_b = 0;
		ov_rows = 8;
		one = 1;
		b1 = smg$begin_pasteboard_update (&pb);
		c1 = smg$create_virtual_display (&ov_rows, &cols, &ov_a);
		row = 1;
		col = 1;
		p1 = smg$paste_virtual_display (&ov_a, &pb, &row, &col);
		probe_line (&ov_a, 1, 1, "A: THE EDIT TEXT IS HERE");
		probe_line (&ov_a, 2, 1, "1: A pastes - watch the screen, press a key");
		probe_line (&ov_a, 3, 1, "2: B (the prompt) pastes over row 1 - key");
		probe_line (&ov_a, 4, 1, "3: the echo write lands on B - key");
		probe_line (&ov_a, 5, 1, "4: B is deleted - the reveal - key");
		probe_line (&ov_a, 6, 1, "5: the second session - key");
		probe_line (&ov_a, 7, 1, "6: B is deleted again - key");
		e1 = smg$end_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		b2 = smg$begin_pasteboard_update (&pb);
		c2 = smg$create_virtual_display (&one, &cols, &ov_b);
		row = 1;
		col = 1;
		p2 = smg$paste_virtual_display (&ov_b, &pb, &row, &col);
		probe_line (&ov_b, 1, 1, "B: THE PROMPT OVERLAY");
		e2 = smg$end_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		b3 = smg$begin_pasteboard_update (&pb);
		probe_line (&ov_b, 1, 24, "X");
		e3 = smg$end_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		b4 = smg$begin_pasteboard_update (&pb);
		d1 = smg$delete_virtual_display (&ov_b);
		e4 = smg$end_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		b5 = smg$begin_pasteboard_update (&pb);
		c3 = smg$create_virtual_display (&one, &cols, &ov_b);
		row = 1;
		col = 1;
		p3 = smg$paste_virtual_display (&ov_b, &pb, &row, &col);
		probe_line (&ov_b, 1, 1, "B: THE PROMPT OVERLAY (SECOND SESSION)");
		e5 = smg$end_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		b6 = smg$begin_pasteboard_update (&pb);
		d2 = smg$delete_virtual_display (&ov_b);
		e6 = smg$end_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		smg$delete_virtual_display (&ov_a);
		printf ("batched ladder (the batch open around every operation):\n");
		printf ("  1  begin            = %08X\n", (unsigned int) b1);
		printf ("  2  create A         = %08X\n", (unsigned int) c1);
		printf ("  3  paste A          = %08X\n", (unsigned int) p1);
		printf ("  4  end (the flush)  = %08X\n", (unsigned int) e1);
		printf ("  5  begin            = %08X\n", (unsigned int) b2);
		printf ("  6  create B         = %08X\n", (unsigned int) c2);
		printf ("  7  paste B          = %08X\n", (unsigned int) p2);
		printf ("  8  end (the flush)  = %08X\n", (unsigned int) e2);
		printf ("  9  begin (the echo) = %08X\n", (unsigned int) b3);
		printf (" 10  end (the flush)  = %08X\n", (unsigned int) e3);
		printf (" 11  begin            = %08X\n", (unsigned int) b4);
		printf (" 12  delete B         = %08X\n", (unsigned int) d1);
		printf (" 13  end (the flush)  = %08X\n", (unsigned int) e4);
		printf (" 14  begin (2nd sess) = %08X\n", (unsigned int) b5);
		printf (" 15  create B(2)      = %08X\n", (unsigned int) c3);
		printf (" 16  paste B(2)       = %08X\n", (unsigned int) p3);
		printf (" 17  end (the flush)  = %08X\n", (unsigned int) e5);
		printf (" 18  begin            = %08X\n", (unsigned int) b6);
		printf (" 19  delete B(2)      = %08X\n", (unsigned int) d2);
		printf (" 20  end (the flush)  = %08X\n", (unsigned int) e6);
	}

	/* The TS-replica (fixed): the backend's EXACT display set and
	 * session sequence - and the honest record of the first
	 * version's bug: it NEVER CREATED the prompt display. The
	 * "long-lived unpasted display" existed only in its comment;
	 * both sessions pasted DISPLAY ID 0, the reported 0012821C
	 * values were the id-0 paste/delete errors (identical for both
	 * calls, both sessions), and the screen rightly never changed -
	 * the apparent reproduction of the TS bug was the probe's own
	 * artifact. The TS display configuration has NEVER been tested
	 * outside TextStar until this section. This version creates the
	 * prompt display (the create's condition captured), re-creates
	 * it for the second session (the backend's pattern), and
	 * captures every condition in its own variable. The bisection
	 * ladder follows, pre-armed for the case the replica fails:
	 * ONE variable changed per section - B1 the paste position,
	 * B2 the display's lifetime, B3 the display count, B4 the
	 * overlapped display's size. */
	if (s1 & 1)
	{
		unsigned long	rp_status;
		unsigned long	rp_ruler;
		unsigned long	rp_edit;
		unsigned long	rp_prompt;
		unsigned long	rp_rows;
		unsigned long	rp_c_status;
		unsigned long	rp_c_ruler;
		unsigned long	rp_c_edit;
		unsigned long	rp_c_prompt;
		unsigned long	rp_paste1;
		unsigned long	rp_del1;
		unsigned long	rp_c2_prompt;
		unsigned long	rp_paste2;
		unsigned long	rp_del2;
		unsigned long	b1_paste;
		unsigned long	b2_paste;
		unsigned long	b3_paste;
		unsigned long	b4_paste;
		unsigned long	bs_edit;
		unsigned long	bs_prompt;
		unsigned long	bs_rows;

		rp_status = 0;
		rp_ruler = 0;
		rp_edit = 0;
		rp_prompt = 0;
		rp_rows = 21;
		rp_c_status = 0;
		rp_c_ruler = 0;
		rp_c_edit = 0;
		rp_c_prompt = 0;
		rp_paste1 = 0;
		rp_del1 = 0;
		rp_c2_prompt = 0;
		rp_paste2 = 0;
		rp_del2 = 0;
		b1_paste = 0;
		b2_paste = 0;
		b3_paste = 0;
		b4_paste = 0;
		bs_edit = 0;
		bs_prompt = 0;
		bs_rows = 21;
		one = 1;
		rp_c_status = smg$create_virtual_display (&one, &cols, &rp_status);
		row = 1;
		col = 1;
		smg$paste_virtual_display (&rp_status, &pb, &row, &col);
		rp_c_ruler = smg$create_virtual_display (&one, &cols, &rp_ruler);
		row = 2;
		col = 1;
		smg$paste_virtual_display (&rp_ruler, &pb, &row, &col);
		rp_c_edit = smg$create_virtual_display (&rp_rows, &cols, &rp_edit);
		row = 3;
		col = 1;
		smg$paste_virtual_display (&rp_edit, &pb, &row, &col);
		rp_c_prompt = smg$create_virtual_display (&one, &cols, &rp_prompt);
		probe_line (&rp_edit, 1, 1, "EDIT: THE TEXT IS HERE");
		probe_line (&rp_edit, 2, 1, "1: the prompt session (the paste at row 3) - key");
		probe_line (&rp_edit, 3, 1, "2: the echo write - key");
		probe_line (&rp_edit, 4, 1, "3: the session end (the delete) - key");
		probe_line (&rp_edit, 5, 1, "4: the second session (the re-create) - key");
		probe_line (&rp_edit, 6, 1, "press a key after each step; watch row 3");

		/* the first prompt session. */
		row = 3;
		col = 1;
		rp_paste1 = smg$paste_virtual_display (&rp_prompt, &pb, &row, &col);
		probe_line (&rp_prompt, 1, 1, "PROMPT: Right margin [0]: ");
		term = 0;
		smg$read_keystroke (&kbd, &term);
		probe_line (&rp_prompt, 1, 26, "50");
		term = 0;
		smg$read_keystroke (&kbd, &term);
		rp_del1 = smg$delete_virtual_display (&rp_prompt);
		rp_prompt = 0;
		term = 0;
		smg$read_keystroke (&kbd, &term);

		/* the second session: the display RE-CREATED first (the
		 * backend's pattern - the first version pasted id 0). */
		rp_c2_prompt = smg$create_virtual_display (&one, &cols, &rp_prompt);
		row = 3;
		col = 1;
		rp_paste2 = smg$paste_virtual_display (&rp_prompt, &pb, &row, &col);
		probe_line (&rp_prompt, 1, 1, "PROMPT: (the second session) ");
		term = 0;
		smg$read_keystroke (&kbd, &term);
		rp_del2 = smg$delete_virtual_display (&rp_prompt);
		rp_prompt = 0;
		term = 0;
		smg$read_keystroke (&kbd, &term);
		/* B1: the paste POSITION - the replica's display set still
		 * up, the prompt created fresh and pasted at (1,1), over
		 * the status display (the known-good position of every
		 * working test). If it appears, pastes work within this
		 * display set and the geometry is the variable (B2 then
		 * separates the position from the lifetime); if not, the
		 * display set itself is the problem (B3/B4 discriminate). */
		smg$create_virtual_display (&one, &cols, &bs_prompt);
		row = 1;
		col = 1;
		b1_paste = smg$paste_virtual_display (&bs_prompt, &pb, &row, &col);
		probe_line (&bs_prompt, 1, 1, "B1 PROMPT AT (1,1)");
		term = 0;
		smg$read_keystroke (&kbd, &term);
		smg$delete_virtual_display (&bs_prompt);
		bs_prompt = 0;
		term = 0;
		smg$read_keystroke (&kbd, &term);
		smg$delete_virtual_display (&rp_edit);
		smg$delete_virtual_display (&rp_ruler);
		smg$delete_virtual_display (&rp_status);

		/* B2: the display's LIFETIME - the edit display back at
		 * (3,1), the prompt created FRESH immediately before the
		 * paste (the per-session pattern). If it appears, the
		 * long-lived unpasted display is the variable. */
		smg$create_virtual_display (&bs_rows, &cols, &bs_edit);
		row = 3;
		col = 1;
		smg$paste_virtual_display (&bs_edit, &pb, &row, &col);
		probe_line (&bs_edit, 1, 1, "B2: the prompt is created FRESH - watch row 3, key");
		smg$create_virtual_display (&one, &cols, &bs_prompt);
		row = 3;
		col = 1;
		b2_paste = smg$paste_virtual_display (&bs_prompt, &pb, &row, &col);
		probe_line (&bs_prompt, 1, 1, "B2 PROMPT (FRESH CREATE)");
		term = 0;
		smg$read_keystroke (&kbd, &term);
		smg$delete_virtual_display (&bs_prompt);
		bs_prompt = 0;
		term = 0;
		smg$read_keystroke (&kbd, &term);
		smg$delete_virtual_display (&bs_edit);
		bs_edit = 0;

		/* B3: the display COUNT - the edit display alone (no
		 * status/ruler above), the prompt created LONG-LIVED (early,
		 * pasted late). If it appears, the status/ruler displays are
		 * the variable; if not, the lifetime remains suspect (B2
		 * decides). */
		smg$create_virtual_display (&bs_rows, &cols, &bs_edit);
		smg$create_virtual_display (&one, &cols, &bs_prompt);
		row = 3;
		col = 1;
		smg$paste_virtual_display (&bs_edit, &pb, &row, &col);
		probe_line (&bs_edit, 1, 1, "B3: no status/ruler, LONG-LIVED prompt - watch row 3, key");
		row = 3;
		col = 1;
		b3_paste = smg$paste_virtual_display (&bs_prompt, &pb, &row, &col);
		probe_line (&bs_prompt, 1, 1, "B3 PROMPT (LONG-LIVED)");
		term = 0;
		smg$read_keystroke (&kbd, &term);
		smg$delete_virtual_display (&bs_prompt);
		bs_prompt = 0;
		term = 0;
		smg$read_keystroke (&kbd, &term);
		smg$delete_virtual_display (&bs_edit);
		bs_edit = 0;

		/* B4: the overlapped display's SIZE - the edit shrunk to 8
		 * rows (the working tests' size), the prompt long-lived,
		 * pasted at (3,1). If it appears, the 21-row edit is the
		 * variable. */
		smg$create_virtual_display (&one, &cols, &bs_prompt);
		bs_rows = 8;
		smg$create_virtual_display (&bs_rows, &cols, &bs_edit);
		row = 3;
		col = 1;
		smg$paste_virtual_display (&bs_edit, &pb, &row, &col);
		probe_line (&bs_edit, 1, 1, "B4: 8-row edit, LONG-LIVED prompt - watch row 3, key");
		row = 3;
		col = 1;
		b4_paste = smg$paste_virtual_display (&bs_prompt, &pb, &row, &col);
		probe_line (&bs_prompt, 1, 1, "B4 PROMPT (8-ROW EDIT)");
		term = 0;
		smg$read_keystroke (&kbd, &term);
		smg$delete_virtual_display (&bs_prompt);
		bs_prompt = 0;
		term = 0;
		smg$read_keystroke (&kbd, &term);
		smg$delete_virtual_display (&bs_edit);
		bs_edit = 0;

		printf ("TS-replica (every condition captured):\n");
		printf ("  create status      = %08X\n", (unsigned int) rp_c_status);
		printf ("  create ruler       = %08X\n", (unsigned int) rp_c_ruler);
		printf ("  create edit        = %08X\n", (unsigned int) rp_c_edit);
		printf ("  create prompt      = %08X\n", (unsigned int) rp_c_prompt);
		printf ("  paste 1 (row 3)    = %08X\n", (unsigned int) rp_paste1);
		printf ("  delete 1           = %08X\n", (unsigned int) rp_del1);
		printf ("  re-create prompt   = %08X\n", (unsigned int) rp_c2_prompt);
		printf ("  paste 2 (row 3)    = %08X\n", (unsigned int) rp_paste2);
		printf ("  delete 2           = %08X\n", (unsigned int) rp_del2);
		printf ("bisects:\n");
		printf ("  B1 paste at (1,1)  = %08X\n", (unsigned int) b1_paste);
		printf ("  B2 paste fresh      = %08X\n", (unsigned int) b2_paste);
		printf ("  B3 paste long-lived = %08X\n", (unsigned int) b3_paste);
		printf ("  B4 paste (8 rows)   = %08X\n", (unsigned int) b4_paste);
		printf ("  the observations: the prompt text at each pause\n");
	}

	/* The batched replica: the SAME display set driven with TS's
	 * literal batch dance - the update batch permanently open (it
	 * opens BEFORE the displays are created, exactly as
	 * ts_term_init does), the session's structural paste
	 * sandwiched between batch_end and batch_begin (the backend's
	 * outside-the-batch pattern), the text writes inside the
	 * batch, and every observation flushed by the end+begin pair
	 * before its pause. The status hint is written PENDING, so
	 * the sandwich's batch_end reveals it at the same moment the
	 * paste happens - prompt_st's exact order. If the unbatched
	 * replica works but this fails, the batch dance is the
	 * variable; if both work, the difference lives in TextStar's
	 * runtime state, not in this sequence. */
	if (s1 & 1)
	{
		unsigned long	br_status;
		unsigned long	br_ruler;
		unsigned long	br_edit;
		unsigned long	br_prompt;
		unsigned long	br_rows;
		unsigned long	br_c_prompt;
		unsigned long	br_paste1;
		unsigned long	br_del1;
		unsigned long	br_c2_prompt;
		unsigned long	br_paste2;
		unsigned long	br_del2;

		br_status = 0;
		br_ruler = 0;
		br_edit = 0;
		br_prompt = 0;
		br_rows = 21;
		br_c_prompt = 0;
		br_paste1 = 0;
		br_del1 = 0;
		br_c2_prompt = 0;
		br_paste2 = 0;
		br_del2 = 0;
		one = 1;
		smg$begin_pasteboard_update (&pb);
		smg$create_virtual_display (&one, &cols, &br_status);
		row = 1;
		col = 1;
		smg$paste_virtual_display (&br_status, &pb, &row, &col);
		smg$create_virtual_display (&one, &cols, &br_ruler);
		row = 2;
		col = 1;
		smg$paste_virtual_display (&br_ruler, &pb, &row, &col);
		smg$create_virtual_display (&br_rows, &cols, &br_edit);
		row = 3;
		col = 1;
		smg$paste_virtual_display (&br_edit, &pb, &row, &col);
		br_c_prompt = smg$create_virtual_display (&one, &cols,
			&br_prompt);
		probe_line (&br_edit, 1, 1, "BEDIT: THE TEXT IS HERE");
		probe_line (&br_edit, 2, 1, "the batched replica: the exact TS flow - key per step");
		probe_line (&br_edit, 3, 1, "1: the init flush - key");
		probe_line (&br_edit, 4, 1, "2: the prompt session - THE PROMPT? - key");
		probe_line (&br_edit, 5, 1, "3: the echo write - key");
		probe_line (&br_edit, 6, 1, "4: the reveal - key");
		smg$end_pasteboard_update (&pb);
		smg$begin_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		/* the prompt session: the backend's exact sandwich - the
		 * pending hint flushed first (prompt_st's order), the
		 * paste OUTSIDE the batch, the batch re-armed, the prompt
		 * text written INSIDE it, the ts_refresh flush. */
		probe_line (&br_status, 1, 1, "BSTATUS: the hint line");
		smg$end_pasteboard_update (&pb);
		row = 3;
		col = 1;
		br_paste1 = smg$paste_virtual_display (&br_prompt, &pb,
			&row, &col);
		smg$begin_pasteboard_update (&pb);
		probe_line (&br_prompt, 1, 1, "BPROMPT: Right margin [0]: ");
		smg$end_pasteboard_update (&pb);
		smg$begin_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		/* the echo write and the flush. */
		probe_line (&br_prompt, 1, 30, "50");
		smg$end_pasteboard_update (&pb);
		smg$begin_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		/* the session end: the delete outside the batch - the
		 * reveal is the delete itself. */
		smg$end_pasteboard_update (&pb);
		br_del1 = smg$delete_virtual_display (&br_prompt);
		br_prompt = 0;
		smg$begin_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		/* the second session: the display re-created INSIDE the
		 * batch (the backend's the_create in the !have branch),
		 * the paste outside it, the text, the flush. */
		br_c2_prompt = smg$create_virtual_display (&one, &cols,
			&br_prompt);
		smg$end_pasteboard_update (&pb);
		row = 3;
		col = 1;
		br_paste2 = smg$paste_virtual_display (&br_prompt, &pb,
			&row, &col);
		smg$begin_pasteboard_update (&pb);
		probe_line (&br_prompt, 1, 1, "BPROMPT: (the second session) ");
		smg$end_pasteboard_update (&pb);
		smg$begin_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);
		smg$end_pasteboard_update (&pb);
		br_del2 = smg$delete_virtual_display (&br_prompt);
		br_prompt = 0;
		smg$begin_pasteboard_update (&pb);
		term = 0;
		smg$read_keystroke (&kbd, &term);

		/* the teardown: the batch closed first, then the
		 * displays. */
		smg$end_pasteboard_update (&pb);
		smg$delete_virtual_display (&br_edit);
		smg$delete_virtual_display (&br_ruler);
		smg$delete_virtual_display (&br_status);
		printf ("batched replica (the exact TS flow):\n");
		printf ("  create prompt      = %08X\n", (unsigned int) br_c_prompt);
		printf ("  paste 1 (outside)  = %08X\n", (unsigned int) br_paste1);
		printf ("  delete 1 (outside) = %08X\n", (unsigned int) br_del1);
		printf ("  re-create prompt   = %08X\n", (unsigned int) br_c2_prompt);
		printf ("  paste 2 (outside)  = %08X\n", (unsigned int) br_paste2);
		printf ("  delete 2 (outside) = %08X\n", (unsigned int) br_del2);
		printf ("  the observations: the prompt at pause 2, the reveal at pause 4\n");
	}


	/* Steps 6-9: sense the CURRENT (post-SMG) characteristics, modify
	 * them (TTSYNC off, PASTHRU on), apply, and read back for
	 * verification (checkpoint D). The modification uses the CURRENT
	 * state, not the pre-SMG saved state, so SMG's legitimate changes
	 * survive. */
	if (chan_ok)
	{
		t4 = tt_sense (tt_chan, tt_cur);
	}
	if (t4 & 1)
	{
		memcpy (tt_new, tt_cur, sizeof (tt_new));
		tt_new[1] &= ~TT$M_TTSYNC;
		tt_new[2] |= TT2$M_PASTHRU;
		memset (iosb, 0, sizeof (iosb));
		t5 = sys$qiow (0, tt_chan, IO$_SETMODE, iosb, 0, 0,
			tt_new, sizeof (tt_new), 0, 0, 0, 0);
		t5iosb = iosb[0];
	}
	if ((t5 & 1) && (t5iosb & 1))
	{
		tt_modified = 1;
		t6 = tt_sense (tt_chan, tt_actual);
		if (t6 & 1)
		{
			chk_pas[3] = ((tt_actual[2] & TT2$M_PASTHRU) != 0);
			chk_tt[3] = ((tt_actual[1] & TT$M_TTSYNC) != 0);
		}
	}

	/* The configuration verdict (the work order's mandatory checks). */
	cfg_ok = chan_ok && tt_saved_ok && ctrl_disabled && (s1 & 1) &&
		kbd_ok && (t5 & 1) && (t5iosb & 1) && chk_pas[3] && !chk_tt[3];

	/* The on-display continuation. */
	if (pasted)
	{
		sprintf (line, "8 raw setmode          status %08X  (iosb %08X)",
			(unsigned int) t5, (unsigned int) t5iosb);
		probe_line (&dsp, 13, 1, line);
		tt_state (line, "chk D after raw  ", tt_actual);
		probe_line (&dsp, 14, 1, line);
		probe_line (&dsp, 15, 1,
			"SWEEP: press 32 keys (the Ctrl keys matter)");
	}

	/* Step 10: the keyboard sweep - count-based, raw codes only, and
	 * only when the configuration verified. A FAILED READ IS
	 * RECORDED, not fatal: its status is painted at the slot and
	 * reported in the summary, and the sweep continues (bounded by
	 * the count). A failed read is itself a finding - the Ctrl+Z
	 * convention terminates SMG's reads - and the FIRST failure also
	 * triggers the KEYBOARD-RECOVERY TEST: the virtual keyboard is
	 * deleted and re-created (the backend fix's mechanism), and the
	 * keys after it show whether the recovery clears the latch. */
	if (cfg_ok && kbd_ok)
	{
		if (pasted)
		{
			row = SWEEP_ROW;
			col = 1;
			smg$set_cursor_abs (&dsp, &row, &col);
		}
		while (nkeys < PROBE_KEYS)
		{
			term = 0;
			w3 = smg$read_keystroke (&kbd, &term);
			keycond[nkeys] = w3;
			if (w3 & 1)
			{
				keys[nkeys] = term;
			}
			else
			{
				keys[nkeys] = 0;	/* a failed read: the
							 * status is the
							 * datum */
			}
			if (nkeys == 0 && chan_ok)
			{
				/* Checkpoint E: did the first read disturb the
				 * raw characteristics? */
				t8 = tt_sense (tt_chan, tt_cur);
				if (t8 & 1)
				{
					chk_pas[4] = ((tt_cur[2] & TT2$M_PASTHRU) != 0);
					chk_tt[4] = ((tt_cur[1] & TT$M_TTSYNC) != 0);
				}
				if (pasted)
				{
					tt_state (line, "chk E after read ", tt_cur);
					probe_line (&dsp, 23, 1, line);
				}
			}
			row = SWEEP_ROW + nkeys / KEY_PER_ROW;
			col = 1 + (nkeys % KEY_PER_ROW) * 12;
			if (w3 & 1)
			{
				sprintf (line, "%04X", (unsigned int) term);
			}
			else
			{
				/* the failed read's status painted at the
				 * slot - eight hex fits the 12-col spacing */
				sprintf (line, "%08X", (unsigned int) w3);
			}
			if (pasted)
			{
				probe_line (&dsp, row, col, line);
			}
			if (!(w3 & 1) && !rec_done)
			{
				/* The KEYBOARD-RECOVERY TEST - the backend
				 * fix's mechanism: a failed read means
				 * the keyboard is latched (the measured
				 * Ctrl+Z EOF condition); delete and
				 * re-create the virtual keyboard. The
				 * keys AFTER this slot show whether the
				 * fresh keyboard clears the latch (codes
				 * deliver again) or the EOF marker lives
				 * in the device's type-ahead (the
				 * failures continue). */
				rec_del = smg$delete_virtual_keyboard (&kbd);
				kbd = 0;
				rec_cre = smg$create_virtual_keyboard (&kbd);
				kbd_ok = ((rec_cre & 1) != 0);
				rec_done = 1;
				if (pasted)
				{
					sprintf (line,
						"kbd re-created: del %08X cre %08X",
						(unsigned int) rec_del,
						(unsigned int) rec_cre);
					probe_line (&dsp, 16, 1, line);
				}
			}
			nkeys++;
		}
		if (pasted)
		{
			probe_line (&dsp, 24, 1, "sweep done");
		}
	}

	/* Step 11: THE LOAD REPLICA - the display bug's instrument. The
	 * maintainer's hardware findings: a file with 20 lines loads
	 * clean, 22 lines (= editlines: text reaches the display's
	 * BOTTOM row) garbles the board - the ruler renders in the
	 * status row, the status update is lost, smg$erase_display
	 * leaves stale cells (the ^K I mixing), the cursor cannot
	 * reach the top rows. ROWS trigger it, not bytes (a 16 KB
	 * file in 20 long lines loads clean) and not the record
	 * format (a Stream_LF file garbles too). This replica runs
	 * the exact sequence inside the permanent update batch, one
	 * observation per keystroke: paint 20 rows / flush, row 21 /
	 * flush, THE BOTTOM ROW (22) / flush - WATCH whether the
	 * physical screen scrolls - then smg$erase_display over the
	 * full-height paint (never probed before - zero coverage),
	 * then the same writes UNBATCHED. Every condition is kept for
	 * the durable summary. */
	lr_b1 = smg$begin_pasteboard_update (&pb);
	lr_c1 = smg$create_virtual_display (&one, &cols, &lr_status);
	row = 1;
	col = 1;
	lr_c2 = smg$paste_virtual_display (&lr_status, &pb, &row, &col);
	lr_c1 = smg$create_virtual_display (&one, &cols, &lr_ruler);
	row = 2;
	lr_c2 = smg$paste_virtual_display (&lr_ruler, &pb, &row, &col);
	lr_rows = 22;
	lr_c1 = smg$create_virtual_display (&lr_rows, &cols, &lr_edit);
	row = 3;
	lr_c2 = smg$paste_virtual_display (&lr_edit, &pb, &row, &col);
	probe_line (&lr_status, 1, 1, "STATUS LINE - the load replica");
	probe_line (&lr_ruler, 1, 1, "ruler");
	for (lr_n = 1; lr_n <= 20; lr_n++)
	{
		sprintf (line, "row %02d of 22 - short lines, in-batch", lr_n);
		probe_line (&lr_edit, lr_n, 1, line);
	}
	lr_b2 = smg$end_pasteboard_update (&pb);
	probe_line (&lr_edit, 24, 1, "20 rows painted - key: 21st");
	term = 0;
	smg$read_keystroke (&kbd, &term);
	lr_b1 = smg$begin_pasteboard_update (&pb);
	probe_line (&lr_edit, 21, 1, "row 21 of 22 - in-batch");
	lr_b2 = smg$end_pasteboard_update (&pb);
	probe_line (&lr_edit, 24, 1, "21 rows - key: THE BOTTOM ROW");
	term = 0;
	smg$read_keystroke (&kbd, &term);
	lr_b1 = smg$begin_pasteboard_update (&pb);
	probe_line (&lr_edit, 22, 1, "row 22 of 22 - THE BOTTOM ROW");
	lr_b2 = smg$end_pasteboard_update (&pb);
	probe_line (&lr_edit, 24, 1, "22 rows - DID THE SCREEN SCROLL? - key");
	term = 0;
	smg$read_keystroke (&kbd, &term);
	/* The ^K I shape: erase the full-height paint + the status
	 * repaint, IN-BATCH. */
	lr_b1 = smg$begin_pasteboard_update (&pb);
	lr_e = smg$erase_display (&lr_edit);
	probe_line (&lr_status, 1, 1, "STATUS LINE - after the erase");
	sprintf (line, "erase status %08X - stale cells above? - key",
		(unsigned int) lr_e);
	probe_line (&lr_status, 1, 30, line);
	lr_b2 = smg$end_pasteboard_update (&pb);
	term = 0;
	smg$read_keystroke (&kbd, &term);
	/* The same dance UNBATCHED: erase + writes are immediate. */
	lr_e2 = smg$erase_display (&lr_edit);
	probe_line (&lr_edit, 1, 1, "unbatched erase + paint - stale cells?");
	probe_line (&lr_status, 1, 1, "STATUS LINE - unbatched");
	probe_line (&lr_ruler, 1, 1, "ruler - unbatched");
	term = 0;
	smg$read_keystroke (&kbd, &term);
	lr_d = smg$delete_virtual_display (&lr_status);
	lr_d = smg$delete_virtual_display (&lr_ruler);
	lr_d = smg$delete_virtual_display (&lr_edit);

	/* Step 11b: THE PER-CELL REPLICA - step 11 painted whole ROW
	 * strings and stayed clean at every threshold, so the
	 * remaining difference to TextStar's paint is the granularity:
	 * the backend's put_text writes ONE CHARACTER per smg$put_chars
	 * (per row: a blank-run clrtoeol, then up to 80 single-cell
	 * calls), plus the status and ruler writers in the same batch.
	 * This replica paints that exact shape - 20 / 21 / 22 rows
	 * with a pause per flush. If the board garbles HERE, the
	 * mechanism is the per-cell call pattern (and the failure
	 * condition is in the summary); if it stays clean, the trigger
	 * is the load's sequence context and the probe gets diffed
	 * against the backend call by call. */
	memset (blanks, ' ', 80);
	blanks[80] = 0;
	lr_b1 = smg$begin_pasteboard_update (&pb);
	lr_c1 = smg$create_virtual_display (&one, &cols, &lr_status);
	row = 1;
	col = 1;
	lr_c2 = smg$paste_virtual_display (&lr_status, &pb, &row, &col);
	lr_c1 = smg$create_virtual_display (&one, &cols, &lr_ruler);
	row = 2;
	lr_c2 = smg$paste_virtual_display (&lr_ruler, &pb, &row, &col);
	lr_rows = 22;
	lr_c1 = smg$create_virtual_display (&lr_rows, &cols, &lr_edit);
	row = 3;
	lr_c2 = smg$paste_virtual_display (&lr_edit, &pb, &row, &col);
	for (lr_n = 1; lr_n <= 20; lr_n++)
	{
		nc = sprintf (line, "CELL row %02d of 22 - per-char puts",
			lr_n);
		probe_line (&lr_edit, lr_n, 1, blanks);	/* the clrtoeol */
		lr_w = 1;
		for (ic = 1; ic <= nc; ic++)
		{
			status = probe_cell (&lr_edit, lr_n, ic,
				line[ic - 1]);
			if (!(status & 1) && (lr_w & 1))
			{
				lr_w = status;	/* the first failure wins */
			}
		}
	}
	lr_b2 = smg$end_pasteboard_update (&pb);
	probe_line (&lr_status, 1, 1, "STATUS LINE - per-cell replica");
	probe_line (&lr_edit, 24, 1, "20 rows PER CELL - key: 21st");
	term = 0;
	smg$read_keystroke (&kbd, &term);
	lr_b1 = smg$begin_pasteboard_update (&pb);
	probe_line (&lr_edit, 21, 1, blanks);
	nc = sprintf (line, "CELL row 21 of 22 - per-char puts");
	for (ic = 1; ic <= nc; ic++)
	{
		status = probe_cell (&lr_edit, 21, ic, line[ic - 1]);
		if (!(status & 1) && (lr_w & 1))
		{
			lr_w = status;
		}
	}
	lr_b2 = smg$end_pasteboard_update (&pb);
	probe_line (&lr_edit, 24, 1, "21 rows PER CELL - key: bottom");
	term = 0;
	smg$read_keystroke (&kbd, &term);
	lr_b1 = smg$begin_pasteboard_update (&pb);
	probe_line (&lr_edit, 22, 1, blanks);
	nc = sprintf (line, "CELL row 22 of 22 - THE BOTTOM ROW");
	for (ic = 1; ic <= nc; ic++)
	{
		status = probe_cell (&lr_edit, 22, ic, line[ic - 1]);
		if (!(status & 1) && (lr_w & 1))
		{
			lr_w = status;
		}
	}
	lr_b2 = smg$end_pasteboard_update (&pb);
	probe_line (&lr_status, 1, 1, "STATUS LINE - per-cell replica");
	probe_line (&lr_edit, 24, 1, "22 rows PER CELL - SCROLLED? - key");
	term = 0;
	smg$read_keystroke (&kbd, &term);
	/* The ^K I shape on the per-cell paint: erase in-batch. */
	lr_b1 = smg$begin_pasteboard_update (&pb);
	lr_e = smg$erase_display (&lr_edit);
	probe_line (&lr_status, 1, 1, "STATUS LINE - after the erase");
	lr_b2 = smg$end_pasteboard_update (&pb);
	term = 0;
	smg$read_keystroke (&kbd, &term);
	lr_d = smg$delete_virtual_display (&lr_status);
	lr_d = smg$delete_virtual_display (&lr_ruler);
	lr_d = smg$delete_virtual_display (&lr_edit);

	/* Step 12: THE CREATE MATRIX - the save-pin mechanism. The
	 * maintainer's report: saving via open() + "rfm=stmlf",
	 * "rat=cr" + fdopen() fails on the target ("error: failed to
	 * write to file", the file not created) - the open() flag
	 * path is the wrong mechanism (fopen's RTL defaults handle
	 * stream access; open()'s may need ctx=stm). Four mechanisms,
	 * one file each, one line written and closed: the conditions
	 * go to the durable summary, and the FILES stay for DIR/FULL -
	 * the record format each got IS the answer (TSOUT_1 also
	 * reports what the plain default creates). */
	m1 = fopen ("TSOUT_1.DAT", "wb");
	if (m1 != (FILE *) NULL)
	{
		fputs ("TextStar create matrix: plain fopen wb\n", m1);
		m1err = ferror (m1);
		m1c = fclose (m1);
		m1 = (FILE *) NULL;
	}
	else
	{
		m1err = 1;
		m1c = 0;
	}
#ifdef VMS_HOST_GATE
	/* The gate's host stdio.h prototypes the 2-argument ANSI
	 * fopen - the DEC C RTL's documented trailing-attribute
	 * extension compiles only on the target (see the vmscheck
	 * entry in AGENTS.md). The gate's variant degenerates to the
	 * plain form; the mechanism is verified on the target. */
	m2 = fopen ("TSOUT_2.DAT", "wb");
#else
	m2 = fopen ("TSOUT_2.DAT", "wb", "rfm=stmlf", "rat=cr");
#endif
	if (m2 != (FILE *) NULL)
	{
		fputs ("TextStar create matrix: fopen + rfm=stmlf rat=cr\n", m2);
		m2err = ferror (m2);
		m2c = fclose (m2);
		m2 = (FILE *) NULL;
	}
	else
	{
		m2err = 1;
		m2c = 0;
	}
	m3 = open ("TSOUT_3.DAT", O_WRONLY | O_CREAT | O_TRUNC, 0644,
		"rfm=stmlf", "rat=cr");
	if (m3 != (unsigned long) -1)
	{
		m3f = fdopen (m3, "wb");
		if (m3f != (FILE *) NULL)
		{
			fputs ("TextStar create matrix: open + attrs + fdopen\n",
				m3f);
			m3err = ferror (m3f);
			m3c = fclose (m3f);
		}
		else
		{
			m3err = 1;
			m3c = -1;
		}
		close ((int) m3);
	}
	else
	{
		m3err = 1;
		m3c = 0;
	}
	m4 = open ("TSOUT_4.DAT", O_WRONLY | O_CREAT | O_TRUNC, 0644,
		"rfm=stmlf", "rat=cr", "ctx=stm");
	if (m4 != (unsigned long) -1)
	{
		m4f = fdopen (m4, "wb");
		if (m4f != (FILE *) NULL)
		{
			fputs ("TextStar create matrix: open + attrs + ctx=stm\n",
				m4f);
			m4err = ferror (m4f);
			m4c = fclose (m4f);
		}
		else
		{
			m4err = 1;
			m4c = -1;
		}
		close ((int) m4);
	}
	else
	{
		m4err = 1;
		m4c = 0;
	}

	/* Teardown: SMG first, then the original terminal configuration
	 * (verified by reading it back), then the CLI mask, then the
	 * channel. */
	if (dsp != 0)
	{
		s8 = smg$delete_virtual_display (&dsp);
	}
	if (kbd_ok)
	{
		s9 = smg$delete_virtual_keyboard (&kbd);
	}
	s10 = smg$delete_pasteboard (&pb);
	if (tt_modified && chan_ok)
	{
		t7 = tt_setmode (tt_chan, tt_orig);
		if (t7 & 1)
		{
			/* Checkpoint F: verify the restoration by reading the
			 * characteristics back. */
			t8 = tt_sense (tt_chan, tt_cur);
			if ((t8 & 1) && memcmp (tt_cur, tt_orig,
				sizeof (tt_orig)) == 0)
			{
				rest_ok = 1;
			}
			chk_pas[5] = ((tt_cur[2] & TT2$M_PASTHRU) != 0);
			chk_tt[5] = ((tt_cur[1] & TT$M_TTSYNC) != 0);
		}
		tt_modified = 0;
	}
	if (ctrl_disabled)
	{
		t9 = lib$enable_ctrl (&ctrl_saved, 0);
		ctrl_disabled = 0;
	}
	if (chan_ok)
	{
		t10 = sys$dassgn (tt_chan);
		tt_chan = 0;
	}

	/* The durable record, on the restored terminal. */
	printf ("Original terminal characteristics:\n");
	printf ("  LW0 = %08X  LW1 = %08X  LW2 = %08X\n",
		(unsigned int) tt_orig[0], (unsigned int) tt_orig[1],
		(unsigned int) tt_orig[2]);
	tt_state (line, "  state:", tt_orig);
	printf ("%s\n", line);
	printf ("Requested terminal characteristics:\n");
	printf ("  LW0 = %08X  LW1 = %08X  LW2 = %08X\n",
		(unsigned int) tt_new[0], (unsigned int) tt_new[1],
		(unsigned int) tt_new[2]);
	tt_state (line, "  state:", tt_new);
	printf ("%s\n", line);
	printf ("SETMODE:\n");
	printf ("  Service status = %08X\n", (unsigned int) t5);
	printf ("  IOSB status    = %08X\n", (unsigned int) t5iosb);
	printf ("Actual terminal characteristics (after the raw mode):\n");
	printf ("  LW0 = %08X  LW1 = %08X  LW2 = %08X\n",
		(unsigned int) tt_actual[0], (unsigned int) tt_actual[1],
		(unsigned int) tt_actual[2]);
	tt_state (line, "  state:", tt_actual);
	printf ("%s\n", line);
	printf ("1  assign channel      status %08X\n", (unsigned int) t1);
	printf ("2  sense original      status %08X\n", (unsigned int) t2);
	printf ("3  cli ctrl disable    status %08X  (requested %08X, previous %08X)\n",
		(unsigned int) t3, (unsigned int) mask,
		(unsigned int) ctrl_saved);
	printf ("4  create_pasteboard   status %08X  (pb %d, size %dx%d)\n",
		(unsigned int) s1, (unsigned int) pb, (int) rows, (int) cols);
	printf ("5  create_keyboard     status %08X  (kbd %d)\n",
		(unsigned int) s2, (unsigned int) kbd);
	printf ("6  create_display      status %08X  (id %d)\n",
		(unsigned int) s3, (unsigned int) dsp);
	printf ("7  paste_display       status %08X\n", (unsigned int) s4);
	printf ("8  raw setmode         status %08X  (iosb %08X)\n",
		(unsigned int) t5, (unsigned int) t5iosb);
	printf ("9  delete_display      status %08X\n", (unsigned int) s8);
	printf ("10 delete_keyboard     status %08X\n", (unsigned int) s9);
	printf ("11 delete_pasteboard   status %08X\n", (unsigned int) s10);
	printf ("12 terminal restore    status %08X  (verified %s)\n",
		(unsigned int) t7, rest_ok ? "MATCH" : "NOT VERIFIED");
	printf ("13 cli ctrl restore    status %08X\n", (unsigned int) t9);
	printf ("14 terminal deassign   status %08X\n", (unsigned int) t10);
	printf ("configuration: %s\n", cfg_ok ? "VERIFIED" : "FAILED");
	printf ("raw ladder (%d bytes):\n", lad_count);
	for (i = 0; i < lad_count; i++)
	{
		printf ("  byte %2d: cond %08X  value %02X\n", i + 1,
			(unsigned int) lad_cond[i], (unsigned int) lad_val[i]);
	}
	trm_report ();
	printf ("keys seen (%d):\n", nkeys);
	for (i = 0; i < nkeys; i++)
	{
		printf ("  key %2d: cond %08X  code %04X\n", i + 1,
			(unsigned int) keycond[i], (unsigned int) keys[i]);
	}
	if (rec_done)
	{
		printf ("kbd recovery: delete %08X  create %08X\n",
			(unsigned int) rec_del, (unsigned int) rec_cre);
	}
	else
	{
		printf ("kbd recovery: not attempted (no failed read)\n");
	}
	printf ("load replica: batch %08X/%08X  last create %08X  last paste %08X\n",
		(unsigned int) lr_b1, (unsigned int) lr_b2,
		(unsigned int) lr_c1, (unsigned int) lr_c2);
	printf ("              erase in-batch %08X  unbatched %08X  delete %08X\n",
		(unsigned int) lr_e, (unsigned int) lr_e2, (unsigned int) lr_d);
	printf ("per-cell replica: first failing cell %08X  (1 = none)\n",
		(unsigned int) lr_w);
	printf ("create matrix (DIR/FULL TSOUT_*.DAT for the formats):\n");
	printf ("  1 plain fopen wb        : %s%s\n",
		m1err ? "WRITE FAILED" : "write ok",
		m1c ? "  close FAILED" : "");
	printf ("  2 fopen + rfm=stmlf cr  : %s%s\n",
		m2err ? "WRITE FAILED" : "write ok",
		m2c ? "  close FAILED" : "");
	printf ("  3 open + attrs + fdopen : %s%s  open cond %08lX\n",
		m3err ? "WRITE FAILED" : "write ok",
		m3c ? "  close FAILED" : "", m3);
	printf ("  4 open + attrs + ctx=stm: %s%s  open cond %08lX\n",
		m4err ? "WRITE FAILED" : "write ok",
		m4c ? "  close FAILED" : "", m4);
	return (cfg_ok ? 0 : 1);
}
