/* smgstub.c - no-op SMG bodies for the LINK half of make vmscheck:
 * a compile-only gate cannot see a missing global definition (the
 * first VAX build failed exactly that way on TS_COLS/TS_LINES), so
 * the gate links the core (-DVMS objects) plus io_vms.o against
 * these and discards the result. The signatures mirror io_vms.c's
 * local prototypes; the '$' identifiers are the VMS idiom. Gate use
 * only: symbol resolution, no behavior. */

#include "descrip.h"

int smg$create_pasteboard (int *pb, int *rows, int *cols, int *flags,
	int *termtype, int *kbd, int *name)
{
	*pb = 1;
	*rows = 24;
	*cols = 80;
	return (1);
}

int smg$create_virtual_display (int *rows, int *cols, int *id,
	int *dispattr, int *videoattr, int *charattr)
{
	*id = 1;
	return (1);
}

int smg$paste_virtual_display (int *id, int *pb, int *row, int *col)
{
	return (1);
}

int smg$delete_virtual_display (int *id)
{
	return (1);
}

int smg$delete_pasteboard (int *pb, int *flags)
{
	return (1);
}

int smg$put_chars (int *id, struct dsc$descriptor_s *text,
	int *len, int *row, int *col, int *flags, int *rend,
	int *complement, int *charset)
{
	return (1);
}

int smg$erase_display (int *id, int *srow, int *scol,
	int *erow, int *ecol)
{
	return (1);
}

int smg$set_cursor_abs (int *id, int *row, int *col)
{
	return (1);
}

int smg$begin_pasteboard_update (int *pb)
{
	return (1);
}

int smg$end_pasteboard_update (int *pb)
{
	return (1);
}

int smg$update_display (int *pb)
{
	return (1);
}

int smg$read_keystroke (int *pb, unsigned int *term, int *prompt,
	int *timeout, int *termset, int *modifiers, int *ast,
	int *extrainput, int *initial, int *kbd)
{
	return (1);
}

int smg$ring_bell (int *id)
{
	return (1);
}
