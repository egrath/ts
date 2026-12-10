/* smgdef.h - DEC-shaped STUB for the macOS syntax gate of
 * src/io_vms.c (make vmscheck). Placeholder values; the real header
 * lives on the target (SYS$LIBRARY / SYS$INCLUDE). Gate use only:
 * compilation type/signature checking, no behavior. */
#ifndef STUB_SMGDEF_H
#define STUB_SMGDEF_H

/* Video rendition bits (symbolic names per DEC - the values must
 * match the target's, the backend only ORs them). */
#define SMG$M_BOLD		0x0001
#define SMG$M_REVERSE		0x0002
#define SMG$M_UNDERLINE		0x0004
#define SMG$M_BLINK		0x0008

#endif /* STUB_SMGDEF_H */
