# 3DS cache for the WinPR cross-build (T04).
#
# Load with `cmake -C cmake/winpr-3ds.cmake` together with devkitPro's
# toolchain file ($DEVKITPRO/cmake/3DS.cmake). It applies the shared minimal
# profile first and then only what differs on the 3DS. See docs/winpr-3ds.md
# for the probe results these values correct.

include(${CMAKE_CURRENT_LIST_DIR}/freerdp-minimal.cmake)

# The desktop reference binary is not built for the 3DS; the test .3dsx and
# later the real client link the static libraries directly.
rdp3ds_set(WITH_SAMPLE OFF)
rdp3ds_set(WITH_CLIENT OFF)

# devkitPro's 3DS.cmake does not set UNIX, so WinPR skips its poll.h probe
# and falls back to select(). libctru provides poll() and the 3DS platform
# module wraps it, so force the poll path.
set(WINPR_HAVE_POLL_H ON CACHE BOOL "3ds-rdp: libctru poll.h" FORCE)

# 3dsx executables are linked at a fixed address with -mword-relocations;
# FreeRDP's -fPIC default only adds GOT overhead there.
rdp3ds_set(CMAKE_POSITION_INDEPENDENT_CODE OFF)
# Keep plain objects in the archives so --gc-sections maps and
# freerdp-size-report.py attribute code to real files (as in the T03
# reference build). LTO can be measured separately later.
rdp3ds_set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)
