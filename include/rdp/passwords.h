#ifndef RDP_PASSWORDS_H
#define RDP_PASSWORDS_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

#include "config/profiles.h"

/*
 * Saved passwords (T19), optional and off by default (the Settings tab's
 * Passwords). The app's side of config/credentials.h: the store, the key
 * from this console's secret (platform_console_secret()), and the rules.
 *
 * - Off: nothing is read or written, as in T13. Turning it off deletes the
 *   file and clears the store in memory.
 * - Only a profile with a user name can have a saved password; it is
 *   bound to the profile's host, port and user name. Changing any of them,
 *   or deleting the profile, forgets it (ui_hosts.c).
 * - A password typed with "Remember" is sealed at once and held in memory
 *   (passwords_hold()); it is written only once the connection is made
 *   (passwords_commit()), so a mistyped one is never saved.
 * - An entry that does not open (another console's file, or changed) is a
 *   profile without a saved password: the log says so, never what it is.
 *
 * Only sealed entries are kept in memory; a password is opened into the
 * caller's buffer when it is needed, and the key is derived for each use
 * and cleared after it. Main thread only. The plain `make` build has none
 * of this (rdp_stub.c): passwords_supported() is false.
 */

typedef enum {
	PASSWORD_NONE,   /* nothing saved, or saving is off */
	PASSWORD_FOUND,  /* in the buffer */
	PASSWORD_BROKEN, /* saved, but it did not open: forgotten in memory, ask for it */
} password_lookup;

/* The build can save passwords at all. */
bool passwords_supported(void);

/*
 * After diag_init() and the profiles: load CREDENTIALS_PATH if enabled
 * (the setting), dropping entries that do not open and ones that no
 * profile matches (in memory only: the file is rewritten at the next save).
 */
void passwords_init(bool enabled, const profile_list *profiles);

bool passwords_enabled(void);

/*
 * Turn saving on (false if this console's secret cannot be read) or off
 * (deletes the file and clears memory; false if the file could not be
 * removed, though memory is cleared and saving is off either way).
 */
bool passwords_enable(bool enabled);

/* p has a saved password (one that opened). */
bool passwords_saved(const profile *p);

/* Open p's password into out (at least CRED_SECRET_MAX bytes); clear it with rdp_wipe() after use. */
password_lookup passwords_get(const profile *p, char *out, size_t size);

/* Seal password for p, to be saved by passwords_commit(). False if it cannot be saved. */
bool passwords_hold(const profile *p, const char *password);
bool passwords_holding(void);
/* The connection was made: save what passwords_hold() sealed. False if nothing was saved. */
bool passwords_commit(void);
/* The connection failed: drop it. */
void passwords_release(void);

/* Drop p's saved password; true if there was one and the file is updated. */
bool passwords_forget(const profile *p);

#endif
