#---------------------------------------------------------------------------------
# Flags for linking the 3DS WinPR build (scripts/winpr-3ds-build.sh) into a
# devkitARM Makefile project. Include after setting:
#
#   WINPR_PREFIX    install prefix of the WinPR cross-build
#   OPENSSL_PREFIX  install prefix of the OpenSSL cross-build
#   COMPAT_INCLUDE  ports/winpr/n3ds/include
#
# then add WINPR_3DS_CFLAGS to CFLAGS, WINPR_3DS_LDFLAGS to LDFLAGS and
# WINPR_3DS_LIBS before -lctru in LIBS.
#---------------------------------------------------------------------------------

# Same compat headers and errno names WinPR itself was built with.
WINPR_3DS_CFLAGS	:=	-I$(COMPAT_INCLUDE) -D__LINUX_ERRNO_EXTENSIONS__ \
				-I$(WINPR_PREFIX)/include/winpr3 \
				-I$(OPENSSL_PREFIX)/include

# Weak references do not pull archive members, so force these in:
# - OpenSSL only weakly references getentropy(). Without it OpenSSL has no
#   seed source and every RAND_bytes()/winpr_RAND() call fails.
#   _getentropy_r is WinPR's n3ds_entropy.c (3DS PS service).
# - newlib's pthread keys weakly reference __syscall_tls_*. Without them
#   pthread_key_create() fails, and with it WinPR threads, GetLastError() and
#   OpenSSL's per-thread state. They are WinPR's n3ds_tls.c.
# scripts/winpr-3ds-build.sh checks the linked test binary for both.
WINPR_3DS_LDFLAGS	:=	-Wl,--undefined=getentropy -Wl,--undefined=_getentropy_r \
				-Wl,--undefined=__syscall_tls_create -Wl,--undefined=__syscall_tls_set \
				-Wl,--undefined=__syscall_tls_get -Wl,--undefined=__syscall_tls_delete \
				-Wl,--gc-sections \
				-L$(WINPR_PREFIX)/lib -L$(OPENSSL_PREFIX)/lib

# A group, because the dependencies run both ways: WinPR calls OpenSSL, and
# OpenSSL calls C library entry points the WinPR 3DS module supplies
# (posix_memalign, getuid, ...).
WINPR_3DS_LIBS		:=	-Wl,--start-group -lwinpr3 -lssl -lcrypto -Wl,--end-group
