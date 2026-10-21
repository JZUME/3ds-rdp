#ifndef CONFIG_KNOWN_HOSTS_H
#define CONFIG_KNOWN_HOSTS_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * Server certificates the user chose to remember (T13), by host and port.
 * Only the SHA-256 fingerprint is kept: it is public, and it is all that is
 * needed to tell the same certificate from a changed one. One line each:
 *
 *   192.168.1.15 3389 sha256 65:b8:9a:...:4d:07
 *
 * The file is separate from FreeRDP's certificate store, which the client
 * never writes to.
 */

/* tests/config-host points it elsewhere. */
#ifndef KNOWN_HOSTS_PATH
#define KNOWN_HOSTS_PATH "sdmc:/3ds/3ds-rdp/known-hosts"
#endif

#define KNOWN_HOSTS_MAX 32
#define KNOWN_HOST_MAX 64
/* 32 bytes as lower-case hex pairs joined by ':' (95 characters), as FreeRDP prints them. */
#define KNOWN_FINGERPRINT_MAX 96

typedef struct {
	char host[KNOWN_HOST_MAX];
	u16 port;
	char sha256[KNOWN_FINGERPRINT_MAX];
} known_host;

typedef struct {
	size_t count;
	known_host items[KNOWN_HOSTS_MAX];
} known_hosts;

/* Exactly 32 hex pairs separated by ':' (either case). */
bool known_fingerprint_valid(const char *fingerprint);

/* Fingerprints compared without regard to case. */
bool known_fingerprint_equal(const char *a, const char *b);

/*
 * Replace hosts with what path holds. A missing file is an empty list and
 * true; invalid lines are skipped and counted in *skipped if not NULL.
 */
bool known_hosts_load(known_hosts *hosts, const char *path, size_t *skipped);
/* Not reentrant: one save at a time. */
bool known_hosts_save(const known_hosts *hosts, const char *path);

/* Host names are compared without regard to case, as DNS does. */
const known_host *known_hosts_find(const known_hosts *hosts, const char *host, u16 port);

/* Add, or replace the fingerprint of an entry. False if invalid or the list is full. */
bool known_hosts_set(known_hosts *hosts, const char *host, u16 port, const char *sha256);

/* True if there was an entry. */
bool known_hosts_remove(known_hosts *hosts, const char *host, u16 port);

#endif
