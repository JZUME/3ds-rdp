# Linux tools for the AVC420 spike (T16). See docs/avc420-3ds.md.
#
#   make -C tests/avc420-host            the reference decoder and its self-test
#   make -C tests/avc420-host capture    the capture client, against the FreeRDP
#                                        scripts/avc420-capture-build.sh builds
#
# The reference decoder needs the FFmpeg headers (libavcodec-dev,
# libavutil-dev); the self-test also needs the ffmpeg command with libx264.

ROOT		:=	../..
comma		:=	,
CC		?=	cc
CFLAGS		:=	-std=gnu11 -g -O2 -Wall -Wextra
FREERDP_SRC	?=	$(ROOT)/.freerdp/src/freerdp
FREERDP_BUILD	?=	$(ROOT)/.freerdp/build/freerdp-avc420
FREERDP_LIBDIRS	=	$(abspath $(FREERDP_BUILD)/client/common $(FREERDP_BUILD)/libfreerdp \
			$(FREERDP_BUILD)/winpr/libwinpr)

.PHONY: run capture clean

run: avc420-ref
	python3 selftest.py

avc420-ref: avc420_ref.c
	$(CC) $(CFLAGS) -o $@ $< $(shell pkg-config --cflags --libs libavcodec libavutil)

capture: avc420-capture

avc420-capture: avc420_capture.c
	$(CC) $(CFLAGS) -Wno-deprecated-declarations -o $@ $< -I$(FREERDP_SRC)/include -I$(FREERDP_BUILD)/include \
		-I$(FREERDP_SRC)/winpr/include -I$(FREERDP_BUILD)/winpr/include \
		$(addprefix -L,$(FREERDP_LIBDIRS)) $(addprefix -Wl$(comma)-rpath$(comma),$(FREERDP_LIBDIRS)) \
		-lfreerdp-client3 -lfreerdp3 -lwinpr3

clean:
	rm -rf avc420-ref avc420-capture selftest.out
