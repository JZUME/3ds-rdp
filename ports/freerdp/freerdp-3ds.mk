#---------------------------------------------------------------------------------
# Flags for linking the 3DS FreeRDP build (scripts/freerdp-3ds-build.sh) into a
# devkitARM Makefile project. Include after setting:
#
#   FREERDP_PREFIX  install prefix of the FreeRDP cross-build
#   WINPR_PREFIX    install prefix of the WinPR cross-build
#   OPENSSL_PREFIX  install prefix of the OpenSSL cross-build
#   COMPAT_INCLUDE  ports/winpr/n3ds/include
#
# then add FREERDP_3DS_CFLAGS to CFLAGS (before the project's own includes),
# FREERDP_3DS_LDFLAGS to LDFLAGS and FREERDP_3DS_LIBS before -lctru in LIBS.
#---------------------------------------------------------------------------------

include $(dir $(lastword $(MAKEFILE_LIST)))../winpr/winpr-3ds.mk

FREERDP_3DS_CFLAGS	:=	$(WINPR_3DS_CFLAGS) -I$(FREERDP_PREFIX)/include/freerdp3

FREERDP_3DS_LDFLAGS	:=	$(WINPR_3DS_LDFLAGS) -L$(FREERDP_PREFIX)/lib

# One group with WinPR and OpenSSL: libfreerdp calls both, and WinPR's 3DS
# module supplies C library entry points OpenSSL needs (see winpr-3ds.mk).
FREERDP_3DS_LIBS	:=	-Wl,--start-group -lfreerdp-client3 -lfreerdp3 -lwinpr3 -lssl -lcrypto -Wl,--end-group
