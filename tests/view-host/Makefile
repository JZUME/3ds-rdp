# Host test of the desktop presentation (T09, T10) and the lower-screen
# pointer (T11): the real rdp_view.c, rdp_region.c, rdp_layout.c and
# ui_pointer.c, built for Linux against stand-ins, with ASan and UBSan.
#
#   make -C tests/view-host        build and run
#
# Needs only a C compiler; not devkitARM.

ROOT	:=	../..
CC	?=	cc
CFLAGS	:=	-std=gnu11 -g -O1 -Wall -Wextra -fno-omit-frame-pointer \
		-fsanitize=address,undefined -fno-sanitize-recover=undefined \
		-Istub -I$(ROOT)/include -I$(ROOT)/source/rdp -I$(ROOT)/source/ui
SOURCES	:=	view_test.c $(ROOT)/source/rdp/rdp_view.c $(ROOT)/source/rdp/rdp_region.c $(ROOT)/source/rdp/rdp_layout.c \
		$(ROOT)/source/ui/ui_pointer.c

.PHONY: run clean

run: view-test
	./view-test

view-test: $(SOURCES) stub/3ds.h $(wildcard $(ROOT)/include/rdp/*.h) $(ROOT)/source/rdp/rdp_view.h \
		$(ROOT)/source/ui/ui_pointer.h $(ROOT)/source/ui/ui_draw.h
	$(CC) $(CFLAGS) -o $@ $(SOURCES)

clean:
	rm -f view-test
