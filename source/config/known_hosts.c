#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "config/config_file.h"
#include "config/known_hosts.h"

#define FINGERPRINT_BYTES 32

bool known_fingerprint_valid(const char *fingerprint)
{
	if (strlen(fingerprint) != FINGERPRINT_BYTES * 3 - 1) {
		return false;
	}
	for (size_t i = 0; i < FINGERPRINT_BYTES * 3 - 1; i++) {
		unsigned char c = (unsigned char)fingerprint[i];

		if (i % 3 == 2 ? c != ':' : !isxdigit(c)) {
			return false;
		}
	}
	return true;
}

bool known_fingerprint_equal(const char *a, const char *b)
{
	return strcasecmp(a, b) == 0;
}

static known_host *find(known_hosts *hosts, const char *host, u16 port)
{
	for (size_t i = 0; i < hosts->count; i++) {
		if (hosts->items[i].port == port && strcasecmp(hosts->items[i].host, host) == 0) {
			return &hosts->items[i];
		}
	}
	return NULL;
}

const known_host *known_hosts_find(const known_hosts *hosts, const char *host, u16 port)
{
	return find((known_hosts *)hosts, host, port);
}

bool known_hosts_set(known_hosts *hosts, const char *host, u16 port, const char *sha256)
{
	known_host *entry;

	if (!config_host_valid(host, KNOWN_HOST_MAX) || port == 0 || !known_fingerprint_valid(sha256)) {
		return false;
	}
	entry = find(hosts, host, port);
	if (entry == NULL) {
		if (hosts->count >= KNOWN_HOSTS_MAX) {
			return false;
		}
		entry = &hosts->items[hosts->count++];
	}
	snprintf(entry->host, sizeof(entry->host), "%s", host);
	entry->port = port;
	/* Stored in FreeRDP's case, so the file and the logs read alike. */
	for (size_t i = 0; i <= strlen(sha256); i++) {
		entry->sha256[i] = (char)tolower((unsigned char)sha256[i]);
	}
	return true;
}

bool known_hosts_remove(known_hosts *hosts, const char *host, u16 port)
{
	known_host *entry = find(hosts, host, port);
	size_t index;

	if (entry == NULL) {
		return false;
	}
	index = (size_t)(entry - hosts->items);
	memmove(entry, entry + 1, (hosts->count - index - 1) * sizeof(*entry));
	hosts->count--;
	memset(&hosts->items[hosts->count], 0, sizeof(*entry));
	return true;
}

/* "host port sha256 fingerprint", nothing more. */
static bool parse_line(char *text, known_hosts *hosts)
{
	char *fields[4];
	char *save = NULL;
	char *end;
	unsigned long port;
	int n = 0;

	for (char *field = strtok_r(text, " \t", &save); field != NULL; field = strtok_r(NULL, " \t", &save)) {
		if (n == 4) {
			return false;
		}
		fields[n++] = field;
	}
	if (n != 4 || strcmp(fields[2], "sha256") != 0) {
		return false;
	}
	port = strtoul(fields[1], &end, 10);
	if (end == fields[1] || *end != '\0' || port < 1 || port > 65535) {
		return false;
	}
	/* A second line for the same host and port would be ambiguous: keep the first. */
	if (known_hosts_find(hosts, fields[0], (u16)port) != NULL) {
		return false;
	}
	return known_hosts_set(hosts, fields[0], (u16)port, fields[3]);
}

bool known_hosts_load(known_hosts *hosts, const char *path, size_t *skipped)
{
	/* A valid line is at most 64 + 6 + 7 + 96 characters. */
	char line[192];
	size_t dropped = 0;
	bool too_long = false;
	FILE *file;

	memset(hosts, 0, sizeof(*hosts));
	if (skipped != NULL) {
		*skipped = 0;
	}
	file = config_open_read(path);
	if (file == NULL) {
		return true;
	}

	while (fgets(line, sizeof(line), file) != NULL) {
		size_t len = strlen(line);
		char *text;

		if (len > 0 && line[len - 1] != '\n' && !feof(file)) {
			too_long = true;
			continue;
		}
		if (too_long) {
			too_long = false;
			dropped++;
			continue;
		}
		text = config_trim(line);
		if (text[0] == '\0' || text[0] == '#') {
			continue;
		}
		if (!parse_line(text, hosts)) {
			dropped++;
		}
	}
	fclose(file);

	if (skipped != NULL) {
		*skipped = dropped;
	}
	return true;
}

bool known_hosts_save(const known_hosts *hosts, const char *path)
{
	/* Too large for the main thread's stack; callers save one list at a time (rdp_trust.c's lock). */
	static char text[128 + KNOWN_HOSTS_MAX * 176];
	size_t used;
	int n;

	n = snprintf(text, sizeof(text),
		"# 3DS RDP: server certificates remembered at the prompt (host port sha256 fingerprint).\n");
	if (n < 0 || (size_t)n >= sizeof(text)) {
		return false;
	}
	used = (size_t)n;
	for (size_t i = 0; i < hosts->count; i++) {
		const known_host *entry = &hosts->items[i];

		n = snprintf(text + used, sizeof(text) - used, "%s %u sha256 %s\n", entry->host, entry->port, entry->sha256);
		if (n < 0 || (size_t)n >= sizeof(text) - used) {
			return false;
		}
		used += (size_t)n;
	}
	return config_write_atomic(path, text, used);
}
