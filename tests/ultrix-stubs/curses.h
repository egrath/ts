/* tests/ultrix-stubs/curses.h - a minimal DEC cursesX-shaped header,
 * GATE-ONLY: enough of ULTRIX's real declarations for io_curses.c to
 * compile under -DULTRIX off-hardware. The 2026-11-30 one-off syntax
 * gate, made permanent (`make ultrixcheck` - the vmscheck lesson: an
 * #ifdef arm that no gate compiles is a chimera blind spot).
 * Placeholder values where the real header's exact forms are
 * unknown; the ULTRIX hardware pass is the behavioral gate. The
 * KEY_* set below covers the codes cursesX actually has (the
 * movement keys); io_curses' #ifndef fallbacks supply the rest (the
 * emulated codes are never delivered by the terminal, so those
 * switch cases stay dead on the target). */
#ifndef CURSES_H_STUB
#define CURSES_H_STUB

#include <stdio.h>

typedef unsigned long	chtype;
typedef unsigned char	bool;

#define TRUE	1
#define FALSE	0
#define ERR	(-1)
#define OK	0

#define A_NORMAL	0L
#define A_UNDERLINE	0x0100L		/* placeholder bits: gate-only */
#define A_BOLD		0x0200L
#define A_REVERSE	0x0400L

extern int	COLS;
extern int	LINES;

typedef struct win_st
{
	int	_dummy;			/* The real WINDOW is opaque */
} WINDOW;

extern WINDOW *	stdscr;
extern WINDOW *	curscr;

/* The functions cursesX actually implements (the documented has-
 * list: initscr/newwin/subwin/newpad, longname/erasechar/killchar,
 * wgetch/newterm, nodelay, the ACS macros - everything else
 * io_curses.c calls is declared in its own #ifdef ULTRIX block). */
extern WINDOW *	initscr (void);
extern WINDOW *	newwin (int, int, int, int);
extern int	wgetch (WINDOW *);
extern int	nodelay (WINDOW *, int);
extern char *	longname (void);

#define ACS_HLINE	((chtype) '-')	/* placeholder: gate-only */

/* The extended key codes cursesX has. */
#define KEY_DOWN	0402
#define KEY_UP		0403
#define KEY_LEFT	0404
#define KEY_RIGHT	0405
#define KEY_HOME	0406
#define KEY_BACKSPACE	0407
#define KEY_DC		0510
#define KEY_DL		0511
#define KEY_IC		0512
#define KEY_EIC		0513
#define KEY_NPAGE	0522
#define KEY_PPAGE	0523
#define KEY_ENTER	0527
#define KEY_SR		0332		/* placeholders in the standard */
#define KEY_SF		0333		/* octal slots, gate-only */

#endif /* CURSES_H_STUB */
