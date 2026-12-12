# #####################################################################
# DESCRIP.MMS - the OpenVMS build (MMS) for TextStar.
#
# The save-set distribution's entry point: unpack the tree, $ MMS.
# Builds [.build_vms]ts.EXE from the ten core sources plus the SMG
# backend in [.src]; the diagnostic probe builds on demand.
#
# Invocations:
#     $ MMS                             build the editor
#     $ MMS [.BUILD_VMS]VMSPROBE.EXE   build the probe
#     $ MMS CLEAN                      delete the objects and the
#                                      executables (keeps the
#                                      [.build_vms] directory)
#
# Notes:
#     - CC/OPTIMIZE is the qualifier set verified on the target
#       (DEC C 6.4, OpenVMS 5.5-2 on VAX); the sources compile
#       clean as shipped.
#     - The link needs TS.OPT (beside this file): a shareable
#       image cannot sit in LINK's input list - the options file
#       is the only way to bind SMGSHR.
#     - The object list appears TWICE by design: once in the
#       dependency macro, once written out in the link action.
#       The LINK command carries its own DCL continuations, and a
#       macro's expansion cannot be trusted to preserve them.
#     - Every object depends on ts.h (help.obj also on version.h),
#       so a header change rebuilds exactly what it touches. The
#       manual recipe's blind spot - stale objects linking as a
#       "working chimera" - cannot happen through MMS.
#     - The manual recipe (no MMS available) lives in the header
#       comment of [.src]io_vms.c; ts.opt travels with it.
#     - Off-hardware, the backend and the core are gated by
#       "make vmscheck" on the development machine; the runtime
#       truth is the hardware pass.
# #####################################################################

CCFLAGS = /OPTIMIZE

OBJS = [.build_vms]ts.OBJ, [.build_vms]io_vms.OBJ, -
       [.build_vms]blocks.OBJ, [.build_vms]edit.OBJ, -
       [.build_vms]macro.OBJ, [.build_vms]command.OBJ, -
       [.build_vms]files.OBJ, [.build_vms]search.OBJ, -
       [.build_vms]data.OBJ, [.build_vms]help.OBJ, -
       [.build_vms]display.OBJ

# The default target: plain "$ MMS" builds the editor.

[.build_vms]ts.EXE : $(OBJS), ts.OPT
 LINK/EXE=[.build_vms]ts.EXE -
     [.build_vms]ts.OBJ, [.build_vms]io_vms.OBJ, -
     [.build_vms]blocks.OBJ, [.build_vms]edit.OBJ, -
     [.build_vms]macro.OBJ, [.build_vms]command.OBJ, -
     [.build_vms]files.OBJ, [.build_vms]search.OBJ, -
     [.build_vms]data.OBJ, [.build_vms]help.OBJ, -
     [.build_vms]display.OBJ, -
     ts.OPT/OPTIONS

# The diagnostic probe (tests/vmsprobe.c - the instrument of the
# hardware passes; see its header for the runbook).

[.build_vms]vmsprobe.EXE : [.build_vms]vmsprobe.OBJ, ts.OPT
 LINK/EXE=[.build_vms]vmsprobe.EXE -
     [.build_vms]vmsprobe.OBJ, ts.OPT/OPTIONS

[.build_vms]vmsprobe.OBJ : [.tests]vmsprobe.C, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

# The build directory, created on demand (the guarded action is
# idempotent - a second MMS run skips it).

build_vms.DIR :
 IF F$SEARCH("build_vms.dir") .EQS. "" THEN CREATE/DIRECTORY [.build_vms]

# The objects: explicit per-object rules (no suffix magic), the
# link's proven order. Each depends on ts.h; help also on
# version.h (the version string lives there).

[.build_vms]ts.OBJ : [.src]ts.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]io_vms.OBJ : [.src]io_vms.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]blocks.OBJ : [.src]blocks.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]edit.OBJ : [.src]edit.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]macro.OBJ : [.src]macro.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]command.OBJ : [.src]command.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]files.OBJ : [.src]files.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]search.OBJ : [.src]search.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]data.OBJ : [.src]data.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]help.OBJ : [.src]help.C, [.src]ts.h, [.src]version.h, -
	build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

[.build_vms]display.OBJ : [.src]display.C, [.src]ts.h, build_vms.DIR
 CC$(CCFLAGS)/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

# CLEAN: the objects and the executables go, the directory stays
# (the guarded deletes work on an empty or missing directory).

CLEAN :
 IF F$SEARCH("[.build_vms]*.OBJ") .NES. "" THEN DELETE/LOG [.build_vms]*.OBJ;*
 IF F$SEARCH("[.build_vms]*.EXE") .NES. "" THEN DELETE/LOG [.build_vms]*.EXE;*
