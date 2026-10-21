#ifndef CONFIG_PROFILES_H
#define CONFIG_PROFILES_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * Connection profiles (T13): host, port, user name and the desktop size to
 * ask for. Saved to PROFILES_PATH as text, one [profile] section each.
 *
 * There is no password field, and none is ever written: the password is
 * typed for each connection. A "password" key found in the file (put there
 * by hand) is ignored and dropped at the next save.
 */

/* tests/config-host points it elsewhere. */
#ifndef PROFILES_PATH
#define PROFILES_PATH "sdmc:/3ds/3ds-rdp/profiles.cfg"
#endif

/* Six fit on the Hosts tab at once. */
#define PROFILE_MAX 6
#define PROFILE_HOST_MAX 64
#define PROFILE_USER_MAX 128

#define PROFILE_DEFAULT_PORT 3389

typedef struct {
	char host[PROFILE_HOST_MAX];
	u16 port;
	/* "user", "DOMAIN\user" or "user@domain"; may be empty (asked for each time). */
	char user[PROFILE_USER_MAX];
	u16 width; /* desktop size asked for: one of profile_size(), or 0 x 0 for the default (Settings tab) */
	u16 height;
} profile;

typedef struct {
	size_t count;
	size_t selected; /* < count, or 0 when count is 0 */
	profile items[PROFILE_MAX];
} profile_list;

/* Port 3389, no user, the default desktop size, no host. */
void profile_defaults(profile *p);

/*
 * Desktop sizes a profile may ask for, smallest first: the top screen, then
 * larger ones with the same 5:3 shape that the client scales down (T08).
 */
size_t profile_size_count(void);
void profile_size(size_t index, u16 *width, u16 *height);
/* "800x480" for the profile's size, "default" for 0 x 0. */
const char *profile_size_name(const profile *p);
const char *profile_size_text(u16 width, u16 height);
/* "800x480" to 800 x 480; "default" to 0 x 0 if allow_default. False for anything else. */
bool profile_size_parse(const char *value, bool allow_default, u16 *width, u16 *height);
/*
 * Step to the next (+1) or previous (-1) size, wrapping; with allow_default
 * the default (0 x 0) comes after the largest. Anything else goes to the first.
 */
void profile_size_step(u16 *width, u16 *height, int step, bool allow_default);
/* profile_size_step() with the default allowed. */
void profile_cycle_size(profile *p, int step);

/* Printable, no control characters (a newline would end the line in the file). */
bool profile_user_valid(const char *user);

/*
 * Replace list with the profiles in path. Invalid entries and keys are
 * skipped, each counted in *skipped if it is not NULL. A missing file is
 * an empty list, and false.
 */
bool profile_list_load(profile_list *list, const char *path, size_t *skipped);
bool profile_list_save(const profile_list *list, const char *path);

/* Appended and selected; false if the list is full or the profile invalid. */
bool profile_list_add(profile_list *list, const profile *p);
void profile_list_remove(profile_list *list, size_t index);

/* The profile is complete enough to connect to. */
bool profile_valid(const profile *p);

#endif
