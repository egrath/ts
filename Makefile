#
# Makefile for TextStar (binary "ts")
#
#--------------------- Compiler Flags ---------------------------
CFLAGS = -O2 -std=c89 -Wpedantic -Wall -Werror
EFLAGS = -DUNIX -D_DEFAULT_SOURCE
LFLAGS = -lncurses
CC = cc
#
# Detect the operating system (ULTRIX needs special curses handling)
UNAME   = $(shell uname -s)
ifeq ($(UNAME), ULTRIX)
	CC = gcc
	CFLAGS += -DULTRIX
	LFLAGS = -lcursesX
endif
#
# Target Directory for "make install"
# BINDIR = /usr/local/bin/
BINDIR = /lbin/
#
#--------------------- Directories ------------------------------
SRCDIR = src
BUILDDIR = build
TARGET = ${BUILDDIR}/ts

SOURCES = ${SRCDIR}/command.c ${SRCDIR}/data.c ${SRCDIR}/display.c \
	${SRCDIR}/edit.c ${SRCDIR}/ts.c ${SRCDIR}/help.c ${SRCDIR}/macro.c ${SRCDIR}/search.c ${SRCDIR}/blocks.c ${SRCDIR}/files.c ${SRCDIR}/io_curses.c

OBJS = ${BUILDDIR}/command.o ${BUILDDIR}/data.o ${BUILDDIR}/display.o \
	${BUILDDIR}/edit.o ${BUILDDIR}/ts.o ${BUILDDIR}/help.o ${BUILDDIR}/macro.o ${BUILDDIR}/search.o ${BUILDDIR}/blocks.o ${BUILDDIR}/files.o ${BUILDDIR}/io_curses.o

################# Do not modify below this line #####################

# One rule for all platforms: plain "make" builds TextStar.
# EFLAGS and LFLAGS are the override points for other targets,
# e.g. make LFLAGS="-lpdcurses" for a DOS/Windows PDCurses port.

.PHONY : ts clean install gcccheck ultrixcheck vmscheck amigacheck

ts	: ${TARGET}

# Pedantic second opinion: Homebrew GCC 16 is often more pedantic
# than clang. Syntax/warning gate only - no objects, no binary.
gcccheck :
	gcc-16 -c ${CFLAGS} -Wextra ${EFLAGS} ${SRCDIR}/ts.c -o /dev/null
	gcc-16 -c ${CFLAGS} -Wextra ${EFLAGS} ${SRCDIR}/data.c -o /dev/null
	gcc-16 -c ${CFLAGS} -Wextra ${EFLAGS} ${SRCDIR}/display.c -o /dev/null
	gcc-16 -c ${CFLAGS} -Wextra ${EFLAGS} ${SRCDIR}/edit.c -o /dev/null
	gcc-16 -c ${CFLAGS} -Wextra ${EFLAGS} ${SRCDIR}/command.c -o /dev/null
	gcc-16 -c ${CFLAGS} -Wextra ${EFLAGS} ${SRCDIR}/search.c -o /dev/null
	gcc-16 -c ${CFLAGS} -Wextra ${EFLAGS} ${SRCDIR}/io_curses.c -o /dev/null
	gcc-16 -c ${CFLAGS} -Wextra ${EFLAGS} ${SRCDIR}/help.c -o /dev/null
	gcc-16 -c ${CFLAGS} -Wextra ${EFLAGS} ${SRCDIR}/macro.c -o /dev/null

# ULTRIX backend syntax gate: compiles the curses backend under
# -DULTRIX against the DEC-shaped stub header (tests/ultrix-stubs/
# curses.h). cursesX cannot be exercised off-hardware; the gate pins
# the file's #ifdef ULTRIX arms (the ungetch/curs_set shims, the
# SIGWINCH resize probe with its synthesized TS_KEY_RESIZE)
# warning-free on both compilers. The behavioral truth is the
# maintainer's ULTRIX hardware pass (a real VT).
ultrixcheck :
	cc -c ${CFLAGS} -Wall -Werror -DULTRIX -Itests/ultrix-stubs ${SRCDIR}/io_curses.c -o /dev/null
	gcc-16 -c -O2 -std=c89 -Wall -Wextra -Werror -DULTRIX -Itests/ultrix-stubs ${SRCDIR}/io_curses.c -o /dev/null
	@echo "ultrixcheck: io_curses.c compiles clean under -DULTRIX against the DEC-shaped stub"

# VMS backend syntax gate: compiles the OpenVMS backend on this
# machine against DEC-shaped stub headers (tests/vms-stubs) - types,
# signatures and the house warning gate only - and the CORE sources
# with -DVMS (their VMS paths: no UNIX/DOS blocks, the feature-
# guarded signals, the VMS crash-save names), then LINKS everything
# against no-op SMG bodies: a compile-only gate cannot see a missing
# global definition (the first VAX build failed exactly that way on
# TS_COLS/TS_LINES), and a link-only gate cannot see dead control
# flow (the second VAX lesson: the prompt overlay's re-create was
# unreachable through put_text's availability gate, so every prompt
# after one session wrote nothing) - so tests/vms-flow.c is BUILT AND
# RUN against the stubs to pin the overlay's open/teardown/re-create
# state machine. tests/vmsprobe.c is compiled too, with the
# strict-prototype warnings suppressed - its SMG/sys externs are
# unprototyped on purpose, and this gate is what catches instrument
# regressions (undeclared variables, missing includes) before they
# reach the VAX. The runtime truth is the maintainer's OpenVMS
# hardware pass. The VMS routine names contain '$' (the VMS C
# idiom), so the dollar warning is suppressed for clang by name;
# gcc-16 has no individual switch (the warning is part of -Wpedantic)
# and this file's gcc-16 line drops -Wpedantic - the only thing it
# can find here is the mandatory '$' naming. -Wall -Wextra -Werror
# still apply.
vmscheck :
	cc -c ${CFLAGS} -Wno-dollar-in-identifier-extension -Wno-strict-prototypes -Wno-deprecated-non-prototype -Itests/vms-stubs ${SRCDIR}/io_vms.c -o /dev/null
	gcc-16 -c -O2 -std=c89 -Wall -Wextra -Werror -Itests/vms-stubs ${SRCDIR}/io_vms.c -o /dev/null
	for f in command data display edit ts help macro search blocks files; do \
		gcc-16 -c -O2 -std=c89 -Wall -Wextra -Werror -DVMS -DVMS_HOST_GATE ${SRCDIR}/$$f.c -o /dev/null || exit 1; \
	done
	@rm -rf build/vmscheck
	@mkdir -p build/vmscheck
	for f in command data display edit ts help macro search blocks files; do \
		gcc-16 -c -O2 -std=c89 -DVMS -DVMS_HOST_GATE ${SRCDIR}/$$f.c -o build/vmscheck/$$f.o || exit 1; \
	done
	@gcc-16 -c -O2 -std=c89 -Itests/vms-stubs ${SRCDIR}/io_vms.c -o build/vmscheck/io_vms.o
	@gcc-16 -c -O2 -std=c89 tests/vms-stubs/smgstub.c -o build/vmscheck/smgstub.o
	@gcc-16 -O2 -std=c89 build/vmscheck/*.o -o build/vmscheck/ts.probe
	@gcc-16 -c -O2 -std=c89 -Wall -Wextra -Werror -Itests/vms-stubs tests/vms-flow.c -o build/vmscheck/vms-flow.o
	@gcc-16 -O2 -std=c89 build/vmscheck/vms-flow.o build/vmscheck/smgstub.o -o build/vmscheck/vms-flow
	@build/vmscheck/vms-flow
	cc -c -O2 -std=c89 -Wall -Werror -DVMS_HOST_GATE -Wno-dollar-in-identifier-extension -Wno-strict-prototypes -Wno-deprecated-non-prototype -Itests/vms-stubs tests/vmsprobe.c -o /dev/null
	gcc-16 -c -O2 -std=c89 -Wall -Wextra -Werror -DVMS_HOST_GATE -Itests/vms-stubs tests/vmsprobe.c -o /dev/null
	cc -c -O2 -std=c89 -Wall -Werror -Wno-dollar-in-identifier-extension -Wno-strict-prototypes -Wno-deprecated-non-prototype -Itests/vms-stubs tests/vms-flow.c -o /dev/null
	@rm -rf build/vmscheck
	@echo "vmscheck: io_vms.c (cc, gcc-16) + core -DVMS + vmsprobe compile clean, link clean, flow test passed"

# amigacheck: the Amiga backend + the -DAMIGA core + the probe,
# compiled AND LINKED against the real vbcc/NDK on this machine
# (a compile-only gate cannot see a missing definition - the
# vmscheck lesson). The result is a real AmigaOS hunk binary,
# discarded afterwards.
amigacheck :
	@rm -rf build/amigacheck
	@mkdir -p build/amigacheck
	VBCC=$(HOME)/opt/vbcc PATH=$(HOME)/opt/vbcc/bin:$$PATH $(HOME)/opt/vbcc/bin/vc +aos68k -I$(HOME)/opt/vbcc/NDK_3.9/Include/include_h -DAMIGA -O4 -speed -cpu=68020 -c ${SRCDIR}/io_amiga.c -o build/amigacheck/io_amiga.o || exit 1
	for f in command data display edit ts help macro search blocks files; do \
		VBCC=$(HOME)/opt/vbcc PATH=$(HOME)/opt/vbcc/bin:$$PATH $(HOME)/opt/vbcc/bin/vc +aos68k -I$(HOME)/opt/vbcc/NDK_3.9/Include/include_h -DAMIGA -O4 -speed -cpu=68020 -c ${SRCDIR}/$$f.c -o build/amigacheck/$$f.o || exit 1; \
	done
	VBCC=$(HOME)/opt/vbcc PATH=$(HOME)/opt/vbcc/bin:$$PATH $(HOME)/opt/vbcc/bin/vc +aos68k -o build/amigacheck/ts build/amigacheck/*.o || exit 1
	VBCC=$(HOME)/opt/vbcc PATH=$(HOME)/opt/vbcc/bin:$$PATH $(HOME)/opt/vbcc/bin/vc +aos68k -I$(HOME)/opt/vbcc/NDK_3.9/Include/include_h -O4 -speed -cpu=68020 -c tests/amigaprobe.c -o build/amigacheck/amigaprobe.o || exit 1
	VBCC=$(HOME)/opt/vbcc PATH=$(HOME)/opt/vbcc/bin:$$PATH $(HOME)/opt/vbcc/bin/vc +aos68k -o build/amigacheck/amigaprobe build/amigacheck/amigaprobe.o || exit 1
	@rm -rf build/amigacheck
	@echo "amigacheck: io_amiga.c + core -DAMIGA + probe compile clean, link clean (a real hunk binary)"


${TARGET}	: ${OBJS}
	${CC} ${CFLAGS} -o ${TARGET} ${OBJS} ${LFLAGS}

clean	:
	rm -f ${OBJS} ${TARGET}

install :
	strip ${TARGET}
	mv ${TARGET} ${BINDIR}

build	:
	mkdir -p ${BUILDDIR}

# Dependencies
#
# The objects depend only on sources and headers - NOT on the build
# directory: a directory's mtime moves whenever a file is created in
# it, which kept re-dating the objects and rebuilding them on every
# make. The recipes create the directory lazily instead, so a fresh
# checkout (no build dir) still builds.

${BUILDDIR}/command.o : ${SRCDIR}/command.c ${SRCDIR}/ts.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/data.o : ${SRCDIR}/data.c ${SRCDIR}/ts.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/display.o : ${SRCDIR}/display.c ${SRCDIR}/ts.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/edit.o : ${SRCDIR}/edit.c ${SRCDIR}/ts.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/ts.o : ${SRCDIR}/ts.c ${SRCDIR}/ts.h ${SRCDIR}/version.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/help.o : ${SRCDIR}/help.c ${SRCDIR}/ts.h ${SRCDIR}/version.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/macro.o : ${SRCDIR}/macro.c ${SRCDIR}/ts.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/search.o : ${SRCDIR}/search.c ${SRCDIR}/ts.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/blocks.o : ${SRCDIR}/blocks.c ${SRCDIR}/ts.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/files.o : ${SRCDIR}/files.c ${SRCDIR}/ts.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@

${BUILDDIR}/io_curses.o : ${SRCDIR}/io_curses.c ${SRCDIR}/ts.h
	@test -d ${BUILDDIR} || mkdir -p ${BUILDDIR}
	${CC} -c ${CFLAGS} ${EFLAGS} $< -o $@
