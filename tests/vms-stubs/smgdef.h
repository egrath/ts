/* smgdef.h - DEC-shaped STUB for the macOS syntax gate of
 * src/io_vms.c (make vmscheck). Placeholder values; the real header
 * lives on the target (SYS$LIBRARY / SYS$INCLUDE). CONFIRMED ON
 * HARDWARE (DEC C 6.4, OpenVMS 5.5, 2026-12-11): smgdef.h exists and
 * also carries the SMG$K_TRM_* terminator codes - there is no
 * smgtrm.h on that install. Gate use only: compilation type/
 * signature checking, no behavior. */
#ifndef STUB_SMGDEF_H
#define STUB_SMGDEF_H

/* Video rendition bits (symbolic names per DEC - the values must
 * match the target's, the backend only ORs them). */
#define SMG$M_BOLD		0x0001
#define SMG$M_REVERSE		0x0002
#define SMG$M_UNDERLINE		0x0004
#define SMG$M_BLINK		0x0008

/* Terminator codes (PLACEHOLDER VALUES, > 0xFF per the terminator-
 * code contract: they must never collide with literal characters;
 * the real values come from the target's smgdef.h and the hardware
 * pass pins them). */
#define SMG$K_TRM_UP		0x0100
#define SMG$K_TRM_DOWN		0x0101
#define SMG$K_TRM_LEFT		0x0102
#define SMG$K_TRM_RIGHT		0x0103
#define SMG$K_TRM_PF1		0x0104
#define SMG$K_TRM_PF2		0x0105
#define SMG$K_TRM_PF3		0x0106
#define SMG$K_TRM_PF4		0x0107
#define SMG$K_TRM_E1		0x0108
#define SMG$K_TRM_E2		0x0109
#define SMG$K_TRM_E3		0x010a
#define SMG$K_TRM_E4		0x010b
#define SMG$K_TRM_E5		0x010c
#define SMG$K_TRM_E6		0x010d
#define SMG$K_TRM_KP0		0x010e
#define SMG$K_TRM_KP1		0x010f
#define SMG$K_TRM_KP2		0x0110
#define SMG$K_TRM_KP3		0x0111
#define SMG$K_TRM_KP4		0x0112
#define SMG$K_TRM_KP5		0x0113
#define SMG$K_TRM_KP6		0x0114
#define SMG$K_TRM_KP7		0x0115
#define SMG$K_TRM_KP8		0x0116
#define SMG$K_TRM_KP9		0x0117
#define SMG$K_TRM_COMMA		0x0118
#define SMG$K_TRM_MINUS		0x0119
#define SMG$K_TRM_PERIOD	0x011a
#define SMG$K_TRM_ENTER		0x011b
#define SMG$K_TRM_DELETE	0x011c
#define SMG$K_TRM_TIMEOUT	0x011d
#define SMG$K_TRM_UNKNOWN	0x011e

#endif /* STUB_SMGDEF_H */
