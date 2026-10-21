# Desktop FreeRDP for the AVC420 spike (T16): the minimal profile with the
# graphics pipeline and H.264 through FFmpeg, as shared libraries for the
# capture client in tests/avc420-host, and the shadow server as a loopback
# AVC420 source.
#
# Load with `cmake -C cmake/freerdp-avc420-capture.cmake ...`. Linux only; this
# never goes into the 3DS build. See docs/avc420-3ds.md.

include(${CMAKE_CURRENT_LIST_DIR}/freerdp-minimal.cmake)

# Shared, so tests/avc420-host links the build tree's libraries. The Sample client
# turns client decoding off, so it never shows the GDI a surface command;
# tests/avc420-host/avc420_capture.c replaces it.
rdp3ds_set(BUILD_SHARED_LIBS ON)
rdp3ds_set(WITH_SAMPLE OFF)

# --- Graphics pipeline ------------------------------------------------------
# rdpgfx is a dynamic channel, so drdynvc comes with it. FreeRDP's command
# line loads rdpdr (with no devices) whenever network auto-detection,
# heartbeats or multitransport are on, and rdpsnd with its silent "fake"
# backend whenever rdpdr is loaded, so the client keeps both. The shadow
# server links the server side of encomsp, remdesk and rdpsnd, and refuses
# every client after activation without the server side of audin. Every
# other channel stays off (so xfreerdp, which WITH_X11 also configures, does
# not build; scripts/avc420-capture-build.sh builds only what it needs).
rdp3ds_set(WITH_CHANNELS ON)
rdp3ds_set(WITH_CLIENT_CHANNELS ON)
rdp3ds_set(WITH_SERVER_CHANNELS ON)
foreach(channel AINPUT CLIPRDR DISP DRIVE ECHO GEOMETRY GFXREDIR LOCATION PARALLEL
		PRINTER RAIL RDP2TCP RDPEAR RDPECAM RDPEI RDPEMSC RDPEWA SERIAL SMARTCARD
		SSHAGENT TELEMETRY TSMF URBDRC VIDEO)
	rdp3ds_set(CHANNEL_${channel} OFF)
endforeach()
foreach(channel AUDIN ENCOMSP REMDESK)
	rdp3ds_set(CHANNEL_${channel} ON)
	rdp3ds_set(CHANNEL_${channel}_CLIENT OFF)
endforeach()
foreach(channel DRDYNVC RDPDR RDPGFX RDPSND)
	rdp3ds_set(CHANNEL_${channel} ON)
endforeach()

# --- H.264 ------------------------------------------------------------------
# The client needs a decoder to advertise AVC420; the shadow server needs an
# encoder. FFmpeg provides both (libavcodec's h264 decoder, libx264).
rdp3ds_set(WITH_FFMPEG ON)
rdp3ds_set(WITH_VIDEO_FFMPEG ON)
rdp3ds_set(WITH_SWSCALE ON)
rdp3ds_set(WITH_DSP_FFMPEG OFF)

# --- Loopback source ----------------------------------------------------------
rdp3ds_set(WITH_SERVER ON)
rdp3ds_set(WITH_SHADOW ON)
rdp3ds_set(WITH_X11 ON)
