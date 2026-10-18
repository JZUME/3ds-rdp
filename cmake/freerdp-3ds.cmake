# 3DS cache for the FreeRDP core cross-build (T05).
#
# Load with `cmake -C cmake/freerdp-3ds.cmake` together with devkitPro's
# toolchain file. It takes the WinPR 3DS cache (the T03 profile plus the 3DS
# overrides) and builds libfreerdp3 and libfreerdp-client3 against the WinPR
# installed by that build, so the WinPR port and its probe results are used
# exactly once. See docs/freerdp-3ds.md.

include(${CMAKE_CURRENT_LIST_DIR}/winpr-3ds.cmake)

# Use the installed 3DS WinPR (find_package(WinPR)) instead of building the
# winpr/ subdirectory again.
rdp3ds_set(FREERDP_UNIFIED_BUILD OFF)
