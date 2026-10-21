# Host test of the T15 clipboard's text conversions, line wrapping and
# size guard: the real rdp_clip.c, built for Linux with ASan and UBSan.
#
#   make -C tests/clip-host        build and run
#
# Needs only a C compiler; not devkitARM.

ROOT	:=	../..
CC	?=	cc
CFLAGS	:=	-std=gnu11 -g -O1 -Wall -Wextra -fno-omit-frame-pointer \
		-fsanitize=address,undefined -fno-sanitize-recover=undefined \
		-Istub -I$(ROOT)/include
SOURCES	:=	clip_test.c $(ROOT)/source/rdp/rdp_clip.c

.PHONY: run clean

run: clip-test
	./clip-test

clip-test: $(SOURCES) stub/3ds.h $(ROOT)/include/rdp/clip.h
	$(CC) $(CFLAGS) -o $@ $(SOURCES)

clean:
	rm -f clip-test
