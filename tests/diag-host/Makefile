# Host test of the diagnostic log's bounds and cleanup (T21): the real
# diag.c, built for Linux against a stand-in for libctru, with ASan and
# UBSan. It writes under ./sdmc:/3ds/3ds-rdp, the app's path made relative.
#
#   make -C tests/diag-host        build and run
#
# Needs only a C compiler; not devkitARM.

ROOT	:=	../..
CC	?=	cc
CFLAGS	:=	-std=gnu11 -g -O1 -Wall -Wextra -fno-omit-frame-pointer \
		-fsanitize=address,undefined -fno-sanitize-recover=undefined \
		-Istub -I$(ROOT)/include -DDIAG_LOG_MAX_BYTES='(16 * 1024)'
SOURCES	:=	diag_test.c $(ROOT)/source/diag/diag.c

.PHONY: run clean

run: diag-test
	rm -rf sdmc:
	./diag-test

diag-test: $(SOURCES) stub/3ds.h stub/app_version_gen.h $(ROOT)/include/diag/diag.h $(ROOT)/include/platform/platform.h
	$(CC) $(CFLAGS) -o $@ $(SOURCES)

clean:
	rm -rf diag-test sdmc:
