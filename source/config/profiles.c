/*
 * Connection profiles (T13). The file, as written:
 *
 *   # 3DS RDP connection profiles. Passwords are never stored here.
 *   selected=0
 *
 *   [profile]
 *   host=192.168.1.15
 *   port=3389
 *   user=casey
 *   size=800x480
 *
 * size=default (or no size) asks for the Settings tab's desktop size.
 *
 * Read back leniently: unknown keys and invalid values are skipped, and a
 * section without a valid host is dropped.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config/config_file.h"
#include "config/profiles.h"

/* The longest line worth reading: a user name and its key. */
#define LINE_MAX_LEN (PROFILE_USER_MAX + 16)

static const struct {
	u16 width;
	u16 height;
	const char *name;
} s_sizes[] = {
	{ 400, 240, "400x240" },
	{ 600, 360, "600x360" },
	{ 800, 480, "800x480" },
	{ 1000, 600, "1000x600" },
	{ 1200, 720, "1200x720" },
};

#define SIZE_COUNT (sizeof(s_sizes) / sizeof(s_sizes[0]))

void profile_defaults(profile *p)
{
	memset(p, 0, sizeof(*p));
	p->port = PROFILE_DEFAULT_PORT;
}

size_t profile_size_count(void)
{
	return SIZE_COUNT;
}

void profile_size(size_t index, u16 *width, u16 *height)
{
	if (index >= SIZE_COUNT) {
		index = 0;
	}
	*width = s_sizes[index].width;
	*height = s_sizes[index].height;
}

/* SIZE_COUNT if it is not one of ours. */
static size_t size_index(u16 width, u16 height)
{
	for (size_t i = 0; i < SIZE_COUNT; i++) {
		if (s_sizes[i].width == width && s_sizes[i].height == height) {
			return i;
		}
	}
	return SIZE_COUNT;
}

const char *profile_size_text(u16 width, u16 height)
{
	size_t i = size_index(width, height);

	if (width == 0 && height == 0) {
		return "default";
	}
	return i < SIZE_COUNT ? s_sizes[i].name : "?";
}

const char *profile_size_name(const profile *p)
{
	return profile_size_text(p->width, p->height);
}

void profile_size_step(u16 *width, u16 *height, int step, bool allow_default)
{
	/* With allow_default, "default" sits after the largest size: SIZE_COUNT + 1 places. */
	size_t places = SIZE_COUNT + (allow_default ? 1 : 0);
	size_t i = size_index(*width, *height);

	if (i == SIZE_COUNT && !(allow_default && *width == 0 && *height == 0)) {
		i = 0;
	} else {
		i = (i + places + (step < 0 ? places - 1 : 1)) % places;
	}
	*width = i < SIZE_COUNT ? s_sizes[i].width : 0;
	*height = i < SIZE_COUNT ? s_sizes[i].height : 0;
}

void profile_cycle_size(profile *p, int step)
{
	profile_size_step(&p->width, &p->height, step, true);
}

bool profile_user_valid(const char *user)
{
	size_t len = strlen(user);

	if (len >= PROFILE_USER_MAX) {
		return false;
	}
	for (size_t i = 0; i < len; i++) {
		unsigned char c = (unsigned char)user[i];

		if (c < 0x20 || c == 0x7f) {
			return false;
		}
	}
	return true;
}

bool profile_valid(const profile *p)
{
	return config_host_valid(p->host, sizeof(p->host)) && p->port != 0 && profile_user_valid(p->user) &&
		(size_index(p->width, p->height) < SIZE_COUNT || (p->width == 0 && p->height == 0));
}

static bool parse_port(const char *value, u16 *out)
{
	char *end;
	unsigned long port = strtoul(value, &end, 10);

	if (end == value || *end != '\0' || port < 1 || port > 65535) {
		return false;
	}
	*out = (u16)port;
	return true;
}

bool profile_size_parse(const char *value, bool allow_default, u16 *width, u16 *height)
{
	if (allow_default && strcmp(value, "default") == 0) {
		*width = 0;
		*height = 0;
		return true;
	}
	for (size_t i = 0; i < SIZE_COUNT; i++) {
		if (strcmp(value, s_sizes[i].name) == 0) {
			*width = s_sizes[i].width;
			*height = s_sizes[i].height;
			return true;
		}
	}
	return false;
}

/* The section just read: kept if it is complete. */
static void close_section(profile_list *list, const profile *p, bool open, size_t *skipped)
{
	if (!open) {
		return;
	}
	if (list->count < PROFILE_MAX && profile_valid(p)) {
		list->items[list->count++] = *p;
	} else {
		(*skipped)++;
	}
}

bool profile_list_load(profile_list *list, const char *path, size_t *skipped)
{
	char line[LINE_MAX_LEN];
	size_t dropped = 0;
	unsigned long selected = 0;
	bool open = false;
	bool too_long = false;
	profile p;
	FILE *file;

	memset(list, 0, sizeof(*list));
	profile_defaults(&p);
	file = config_open_read(path);
	if (file == NULL) {
		if (skipped != NULL) {
			*skipped = 0;
		}
		return false;
	}

	while (fgets(line, sizeof(line), file) != NULL) {
		size_t len = strlen(line);
		char *text;
		char *eq;
		char *key;
		char *value;
		bool ok = true;

		/* The rest of a line too long for the buffer: skip it with its start. */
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
		if (strcmp(text, "[profile]") == 0) {
			close_section(list, &p, open, &dropped);
			profile_defaults(&p);
			open = true;
			continue;
		}

		eq = strchr(text, '=');
		if (eq == NULL) {
			dropped++;
			continue;
		}
		*eq = '\0';
		key = config_trim(text);
		value = config_trim(eq + 1);

		if (!open) {
			if (strcmp(key, "selected") == 0) {
				selected = strtoul(value, NULL, 10);
			} else {
				ok = false;
			}
		} else if (strcmp(key, "host") == 0) {
			ok = config_host_valid(value, sizeof(p.host));
			if (ok) {
				snprintf(p.host, sizeof(p.host), "%s", value);
			}
		} else if (strcmp(key, "port") == 0) {
			ok = parse_port(value, &p.port);
		} else if (strcmp(key, "user") == 0) {
			ok = profile_user_valid(value);
			if (ok) {
				snprintf(p.user, sizeof(p.user), "%s", value);
			}
		} else if (strcmp(key, "size") == 0) {
			ok = profile_size_parse(value, true, &p.width, &p.height);
		} else {
			/* Including "password": never read, never written back. */
			ok = false;
		}
		if (!ok) {
			dropped++;
		}
	}
	close_section(list, &p, open, &dropped);
	fclose(file);

	list->selected = selected < list->count ? (size_t)selected : 0;
	if (skipped != NULL) {
		*skipped = dropped;
	}
	return true;
}

bool profile_list_save(const profile_list *list, const char *path)
{
	/* Each section is at most about 250 bytes. */
	char text[128 + PROFILE_MAX * (PROFILE_HOST_MAX + PROFILE_USER_MAX + 64)];
	size_t used = 0;
	int n;

	n = snprintf(text, sizeof(text), "# 3DS RDP connection profiles. Passwords are never stored here.\nselected=%lu\n",
		(unsigned long)list->selected);
	if (n < 0 || (size_t)n >= sizeof(text)) {
		return false;
	}
	used = (size_t)n;

	for (size_t i = 0; i < list->count && i < PROFILE_MAX; i++) {
		const profile *p = &list->items[i];

		if (!profile_valid(p)) {
			continue;
		}
		n = snprintf(text + used, sizeof(text) - used, "\n[profile]\nhost=%s\nport=%u\nuser=%s\nsize=%s\n", p->host,
			p->port, p->user, profile_size_name(p));
		if (n < 0 || (size_t)n >= sizeof(text) - used) {
			return false;
		}
		used += (size_t)n;
	}
	return config_write_atomic(path, text, used);
}

bool profile_list_add(profile_list *list, const profile *p)
{
	if (list->count >= PROFILE_MAX || !profile_valid(p)) {
		return false;
	}
	list->items[list->count] = *p;
	list->selected = list->count;
	list->count++;
	return true;
}

void profile_list_remove(profile_list *list, size_t index)
{
	if (index >= list->count) {
		return;
	}
	memmove(&list->items[index], &list->items[index + 1], (list->count - index - 1) * sizeof(list->items[0]));
	list->count--;
	memset(&list->items[list->count], 0, sizeof(list->items[0]));
	if (list->selected >= list->count) {
		list->selected = list->count > 0 ? list->count - 1 : 0;
	} else if (list->selected > index) {
		list->selected--;
	}
}
