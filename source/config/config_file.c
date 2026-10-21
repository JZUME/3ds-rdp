#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "config/config_file.h"

/* Room for the longest path in DIAG_DIR plus ".tmp". */
#define PATH_MAX_LEN 128

char *config_trim(char *text)
{
	char *end;

	while (isspace((unsigned char)*text)) {
		text++;
	}

	end = text + strlen(text);
	while (end > text && isspace((unsigned char)end[-1])) {
		*--end = '\0';
	}

	return text;
}

static bool tmp_path(char *out, size_t size, const char *path)
{
	int n = snprintf(out, size, "%s.tmp", path);

	return n > 0 && (size_t)n < size;
}

FILE *config_open_read(const char *path)
{
	char tmp[PATH_MAX_LEN];
	FILE *file = fopen(path, "r");

	if (file == NULL && tmp_path(tmp, sizeof(tmp), path)) {
		file = fopen(tmp, "r");
	}
	return file;
}

bool config_write_atomic(const char *path, const char *text, size_t length)
{
	char tmp[PATH_MAX_LEN];
	FILE *file;
	bool ok;

	if (!tmp_path(tmp, sizeof(tmp), path)) {
		return false;
	}

	file = fopen(tmp, "w");
	if (file == NULL) {
		return false;
	}
	ok = fwrite(text, 1, length, file) == length;
	ok = fflush(file) == 0 && ok;
	ok = fclose(file) == 0 && ok;
	if (!ok) {
		remove(tmp);
		return false;
	}

	/* POSIX renames over the old file; the 3DS's sdmc driver refuses to. */
	if (rename(tmp, path) == 0) {
		return true;
	}
	remove(path);
	if (rename(tmp, path) == 0) {
		return true;
	}
	/* path.tmp stays: config_open_read() falls back to it. */
	return false;
}

bool config_host_valid(const char *host, size_t max)
{
	size_t len = strlen(host);

	if (len == 0 || len >= max) {
		return false;
	}
	for (size_t i = 0; i < len; i++) {
		unsigned char c = (unsigned char)host[i];

		if (!isalnum(c) && c != '.' && c != '-' && c != '_') {
			return false;
		}
	}
	return true;
}
