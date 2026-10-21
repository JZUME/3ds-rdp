# Windows build of the AVC420 capture client (T16), cross-compiled with
# MinGW-w64: the capture profile without the Linux-only parts, static, with
# Windows' own H.264 decoder (Media Foundation) instead of FFmpeg, so the
# client is one .exe that needs nothing installed.
#
# Load with `cmake -C cmake/freerdp-avc420-capture-windows.cmake ...` and
# FreeRDP's scripts/mingw64.cmake as the toolchain; see
# scripts/avc420-capture-windows.sh.

include(${CMAKE_CURRENT_LIST_DIR}/freerdp-avc420-capture.cmake)

rdp3ds_set(BUILD_SHARED_LIBS OFF)

# No loopback source and no X11 on Windows.
rdp3ds_set(WITH_SERVER OFF)
rdp3ds_set(WITH_SERVER_CHANNELS OFF)
rdp3ds_set(WITH_SHADOW OFF)
rdp3ds_set(WITH_X11 OFF)
rdp3ds_set(WITH_CLIENT_WINDOWS OFF)

# H.264 from Media Foundation, which every Windows 10 and 11 desktop has.
# FreeRDP marks it experimental; the capture records the updates whether or
# not they decode, so a decoder failure costs only the desktop timing.
rdp3ds_set(WITH_FFMPEG OFF)
rdp3ds_set(WITH_VIDEO_FFMPEG OFF)
rdp3ds_set(WITH_SWSCALE OFF)
rdp3ds_set(WITH_MEDIA_FOUNDATION ON)
