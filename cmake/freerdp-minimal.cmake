# Minimal FreeRDP/WinPR feature set for 3DS RDP (T03).
#
# Load with `cmake -C cmake/freerdp-minimal.cmake ...`. The same switches are
# meant to carry over to the devkitARM cross-build (T04/T05), so keep anything
# host-specific out of this file. See docs/freerdp-audit.md for the reasoning
# behind each group.

macro(rdp3ds_set name value)
	set(${name} ${value} CACHE BOOL "3ds-rdp minimal profile" FORCE)
endmacro()

# --- Build shape ------------------------------------------------------------
# The 3DS has no dynamic loader for homebrew, so everything is static.
rdp3ds_set(BUILD_SHARED_LIBS OFF)
rdp3ds_set(BUILD_TESTING OFF)
rdp3ds_set(BUILD_FUZZERS OFF)
rdp3ds_set(BUILD_BENCHMARK OFF)
rdp3ds_set(WITH_MANPAGES OFF)
rdp3ds_set(WITH_DOCUMENTATION OFF)
rdp3ds_set(WITH_CLANG_FORMAT OFF)
rdp3ds_set(WITH_CCACHE OFF)
rdp3ds_set(WITH_WINPR_TOOLS OFF)
rdp3ds_set(WITH_WINPR_TOOLS_CLI OFF)
rdp3ds_set(WITH_RDTK OFF)
rdp3ds_set(WITH_THIRD_PARTY OFF)
rdp3ds_set(WITH_VERBOSE_WINPR_ASSERT OFF)
rdp3ds_set(USE_VERSION_FROM_GIT_TAG OFF)
rdp3ds_set(USE_GIT_FOR_REVISION OFF)
rdp3ds_set(WITH_FREERDP_DEPRECATED OFF)
rdp3ds_set(WITH_WINPR_DEPRECATED OFF)
rdp3ds_set(WITH_FREERDP_DEPRECATED_COMMANDLINE OFF)

# --- Client / server --------------------------------------------------------
# Keep libfreerdp-client (context, entry points, settings helpers) and the
# tiny Sample client as the desktop reference binary (sfreerdp).
rdp3ds_set(WITH_CLIENT_COMMON ON)
rdp3ds_set(WITH_CLIENT ON)
rdp3ds_set(WITH_SAMPLE ON)
rdp3ds_set(WITH_CLIENT_SDL OFF)
rdp3ds_set(WITH_X11 OFF)
rdp3ds_set(WITH_WAYLAND OFF)
rdp3ds_set(WITH_CLIENT_INTERFACE OFF)
rdp3ds_set(WITH_SERVER OFF)
rdp3ds_set(WITH_SERVER_INTERFACE OFF)
rdp3ds_set(WITH_SERVER_CHANNELS OFF)
rdp3ds_set(WITH_SHADOW OFF)
rdp3ds_set(WITH_PROXY OFF)
rdp3ds_set(WITH_PROXY_APP OFF)
rdp3ds_set(WITH_PROXY_MODULES OFF)
rdp3ds_set(WITH_PLATFORM_SERVER OFF)

# --- Virtual channels -------------------------------------------------------
# Only the graphics pipeline (T18): the drdynvc static channel and the
# rdpgfx dynamic channel it carries, client side, built into
# libfreerdp-client. Classic sessions load neither. Every other channel is
# off by name; clipboard (T15) and anything else gets switched back on
# individually later.
rdp3ds_set(WITH_CHANNELS ON)
rdp3ds_set(WITH_CLIENT_CHANNELS ON)
rdp3ds_set(CHANNEL_DRDYNVC ON)
rdp3ds_set(CHANNEL_DRDYNVC_CLIENT ON)
rdp3ds_set(CHANNEL_RDPGFX ON)
rdp3ds_set(CHANNEL_RDPGFX_CLIENT ON)
foreach(channel AINPUT AUDIN CLIPRDR DISP DRIVE ECHO ENCOMSP GEOMETRY GFXREDIR LOCATION PARALLEL PRINTER RAIL
	RDP2TCP RDPDR RDPEAR RDPECAM RDPEI RDPEMSC RDPEWA RDPSND REMDESK SERIAL SMARTCARD SSHAGENT TELEMETRY TSMF
	URBDRC VIDEO)
	rdp3ds_set(CHANNEL_${channel} OFF)
endforeach()

# --- Crypto / TLS -----------------------------------------------------------
# libfreerdp's TLS, X.509 and NLA code is written against OpenSSL; mbedTLS
# is only an experimental WinPR backend and LibreSSL is marked experimental.
rdp3ds_set(WITH_OPENSSL ON)
rdp3ds_set(WITH_MBEDTLS OFF)
rdp3ds_set(WITH_LIBRESSL OFF)
# NTLM needs MD4 and RC4, which OpenSSL 3 only ships in the legacy provider.
# Use FreeRDP's built-in copies so we never depend on loading that provider.
rdp3ds_set(WITH_INTERNAL_MD4 ON)
rdp3ds_set(WITH_INTERNAL_RC4 ON)
rdp3ds_set(WITH_INTERNAL_MD5 OFF)
rdp3ds_set(WITH_TLS_DATA_LIMIT OFF)

# --- Authentication ---------------------------------------------------------
# NTLMv2 inside CredSSP/SPNEGO only. Kerberos, Azure AD and smart cards are
# deferred in docs/technical-basis.md.
rdp3ds_set(WITH_KRB5 OFF)
rdp3ds_set(WITH_AAD OFF)
rdp3ds_set(WITH_JSON_DISABLED ON)
rdp3ds_set(WITH_PCSC OFF)
rdp3ds_set(WITH_SMARTCARD_PCSC OFF)
rdp3ds_set(WITH_SMARTCARD_EMULATE OFF)
rdp3ds_set(WITH_SMARTCARD_INSPECT OFF)
rdp3ds_set(WITH_PKCS11 OFF)
rdp3ds_set(WITH_SSO_MIB OFF)
rdp3ds_set(WITH_NATIVE_SSPI OFF)

# --- Graphics / codecs ------------------------------------------------------
# Classic bitmap updates and orders, and for the graphics pipeline (T18)
# FreeRDP's own RemoteFX progressive, planar, ClearCodec and uncompressed
# decoders, which are always built. No H.264 (AVC420 is deferred by T16, so
# the pipeline advertises AVC disabled), AV1, JPEG or scaling libraries. The
# ARM11 has no NEON, so SIMD paths are disabled outright.
rdp3ds_set(WITH_FFMPEG OFF)
rdp3ds_set(WITH_DSP_FFMPEG OFF)
rdp3ds_set(WITH_VIDEO_FFMPEG OFF)
rdp3ds_set(WITH_SWSCALE OFF)
rdp3ds_set(WITH_CAIRO OFF)
rdp3ds_set(WITH_OPENH264 OFF)
rdp3ds_set(WITH_MEDIA_FOUNDATION OFF)
rdp3ds_set(WITH_MEDIACODEC OFF)
rdp3ds_set(WITH_GFX_AV1 OFF)
rdp3ds_set(WITH_GFX_AZURE OFF)
rdp3ds_set(WITH_GFX_FRAME_DUMP OFF)
rdp3ds_set(WITH_AOM OFF)
rdp3ds_set(WITH_DAV1D OFF)
rdp3ds_set(WITH_YUV OFF)
rdp3ds_set(WITH_JPEG OFF)
rdp3ds_set(WITH_LODEPNG OFF)
rdp3ds_set(WINPR_UTILS_IMAGE_PNG OFF)
rdp3ds_set(WINPR_UTILS_IMAGE_JPEG OFF)
rdp3ds_set(WINPR_UTILS_IMAGE_WEBP OFF)
rdp3ds_set(WITH_SIMD OFF)
rdp3ds_set(WITH_OPENCL OFF)
rdp3ds_set(WITH_CURSOR_DUMP OFF)

# --- Audio ------------------------------------------------------------------
rdp3ds_set(WITH_OPUS OFF)
rdp3ds_set(WITH_FDK_AAC OFF)
rdp3ds_set(WITH_GSM OFF)
rdp3ds_set(WITH_LAME OFF)
rdp3ds_set(WITH_FAAD2 OFF)
rdp3ds_set(WITH_FAAC OFF)
rdp3ds_set(WITH_SOXR OFF)
rdp3ds_set(WITH_DSP_EXPERIMENTAL OFF)
rdp3ds_set(WITH_ALSA OFF)
rdp3ds_set(WITH_PULSE OFF)
rdp3ds_set(WITH_OSS OFF)
rdp3ds_set(WITH_SNDIO OFF)
rdp3ds_set(WITH_OPENSLES OFF)
rdp3ds_set(WITH_AAUDIO OFF)

# --- Host integration -------------------------------------------------------
rdp3ds_set(WITH_CUPS OFF)
rdp3ds_set(WITH_FUSE OFF)
rdp3ds_set(WITH_URIPARSER OFF)
rdp3ds_set(WITH_SYSTEMD OFF)
rdp3ds_set(WITH_CWALK OFF)
rdp3ds_set(USE_UNWIND OFF)
rdp3ds_set(USE_EXECINFO OFF)
# No ICU on the 3DS; use WinPR's own UTF-8/UTF-16 conversion and the
# compiled-in timezone table rather than ICU or files on disk.
rdp3ds_set(WITH_UNICODE_BUILTIN ON)
rdp3ds_set(WITH_TIMEZONE_ICU OFF)
rdp3ds_set(WITH_TIMEZONE_COMPILED ON)
rdp3ds_set(WITH_TIMEZONE_FROM_FILE OFF)
rdp3ds_set(WITH_TIMEZONE_UPDATER OFF)
rdp3ds_set(WITH_KEYBOARD_LAYOUT_FROM_FILE OFF)

# --- Debug ------------------------------------------------------------------
# WITH_DEBUG_ALL can leak secrets into logs; never enable it here.
rdp3ds_set(WITH_DEBUG_ALL OFF)
