# Host test of the T13 profiles, the app settings, saved certificate decisions,
# certificate checks and the T19 saved passwords: the real config_file.c,
# profiles.c, known_hosts.c, credentials.c, rdp_trust.c, rdp_cert.c and
# rdp_passwords.c, built for Linux against a stand-in for libctru and the
# system's OpenSSL, with ASan and UBSan.
#
#   make -C tests/config-host        build and run
#
# Needs a C compiler and OpenSSL 3's headers (libssl-dev); not devkitARM.

ROOT	:=	../..
CC	?=	cc
CFLAGS	:=	-std=gnu11 -g -O1 -Wall -Wextra -fno-omit-frame-pointer \
		-fsanitize=address,undefined -fno-sanitize-recover=undefined \
		-Istub -I$(ROOT)/include -I$(ROOT)/source/rdp \
		-DKNOWN_HOSTS_PATH='"config-host-files/known-hosts"' \
		-DCREDENTIALS_PATH='"config-host-files/credentials.bin"'
LIBS	:=	-lcrypto
SOURCES	:=	config_test.c $(ROOT)/source/config/config_file.c $(ROOT)/source/config/profiles.c $(ROOT)/source/config/settings.c \
		$(ROOT)/source/config/known_hosts.c $(ROOT)/source/config/credentials.c $(ROOT)/source/rdp/rdp_trust.c \
		$(ROOT)/source/rdp/rdp_cert.c $(ROOT)/source/rdp/rdp_passwords.c

.PHONY: run clean

run: config-test
	rm -rf config-host-files
	./config-test

config-test: $(SOURCES) stub/3ds.h $(wildcard $(ROOT)/include/config/*.h) $(ROOT)/include/rdp/trust.h \
		$(ROOT)/include/rdp/passwords.h $(ROOT)/include/platform/platform.h $(ROOT)/source/rdp/rdp_cert.h
	$(CC) $(CFLAGS) -o $@ $(SOURCES) $(LIBS)

clean:
	rm -rf config-test config-host-files
