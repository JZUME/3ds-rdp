/*
 * Saved passwords (T19): the rules in rdp/passwords.h on the store in
 * config/credentials.c. Built with FreeRDP (it needs OpenSSL), and in
 * tests/config-host; rdp_stub.c stands in for a plain `make`.
 */
#include <stdio.h>
#include <string.h>

#include "config/credentials.h"
#include "diag/diag.h"
#include "platform/platform.h"
#include "rdp/passwords.h"

static bool s_enabled;
static cred_store s_store;
/* The store as it will be once saved: the one in memory changes only after the file has. */
static cred_store s_next;
static cred_entry s_pending;
static bool s_holding;

/* Derived for each use; the caller clears it. */
static bool derive(const cred_store *store, cred_key *key)
{
	u8 secret[PLATFORM_SECRET_SIZE];
	bool ok = platform_console_secret(secret) && cred_derive_key(store, secret, sizeof(secret), key);

	cred_wipe(secret, sizeof(secret));
	return ok;
}

static void remove_file(void)
{
	remove(CREDENTIALS_PATH);
	remove(CREDENTIALS_PATH ".tmp");
}

static bool file_exists(void)
{
	FILE *file = fopen(CREDENTIALS_PATH, "rb");

	if (file == NULL) {
		file = fopen(CREDENTIALS_PATH ".tmp", "rb");
	}
	if (file != NULL) {
		fclose(file);
		return true;
	}
	return false;
}

/* s_next written (or the file removed when it is empty), then made current. */
static bool save_next(void)
{
	bool ok;

	if (s_next.count == 0) {
		remove_file();
		ok = !file_exists();
	} else {
		ok = cred_store_save(&s_next, CREDENTIALS_PATH);
	}
	if (ok) {
		s_store = s_next;
	} else {
		diag_logf("passwords: could not save %s", CREDENTIALS_PATH);
	}
	cred_wipe(&s_next, sizeof(s_next));
	return ok;
}

static bool profile_matches(const profile_list *profiles, const cred_entry *e)
{
	for (size_t i = 0; i < profiles->count; i++) {
		const profile *p = &profiles->items[i];

		if (p->port == e->port && strcmp(p->host, e->host) == 0 && strcmp(p->user, e->user) == 0) {
			return true;
		}
	}
	return false;
}

bool passwords_supported(void)
{
	return true;
}

void passwords_init(bool enabled, const profile_list *profiles)
{
	size_t skipped = 0;
	size_t broken = 0;
	size_t orphans = 0;
	cred_key key;

	cred_store_clear(&s_store);
	s_enabled = false;
	if (!enabled) {
		diag_logf("passwords: saving off");
		return;
	}
	if (!passwords_enable(true)) {
		return;
	}
	if (!cred_store_load(&s_store, CREDENTIALS_PATH, &skipped)) {
		cred_store_init(&s_store);
		diag_logf("passwords: saving on, none saved%s", file_exists() ? " (file not readable: replaced at the next save)" : "");
		return;
	}
	if (derive(&s_store, &key)) {
		broken = cred_store_verify(&s_store, &key);
	} else {
		broken = s_store.count;
		s_store.count = 0;
	}
	cred_wipe(&key, sizeof(key));

	for (size_t i = 0; i < s_store.count;) {
		const cred_entry *e = &s_store.items[i];

		if (profile_matches(profiles, e)) {
			i++;
		} else {
			cred_store_remove(&s_store, e->host, e->port, e->user);
			orphans++;
		}
	}
	diag_logf("passwords: saving on, %lu saved", (unsigned long)s_store.count);
	if (broken > 0) {
		diag_logf("passwords: %lu could not be opened (another console's file, or changed): asked for instead",
			(unsigned long)broken);
	}
	if (skipped > 0 || orphans > 0) {
		diag_logf("passwords: %lu invalid entries skipped, %lu for no profile dropped", (unsigned long)skipped,
			(unsigned long)orphans);
	}
}

bool passwords_enabled(void)
{
	return s_enabled;
}

bool passwords_enable(bool enabled)
{
	u8 secret[PLATFORM_SECRET_SIZE];
	bool ok;

	if (enabled) {
		ok = platform_console_secret(secret);
		cred_wipe(secret, sizeof(secret));
		if (!ok) {
			diag_logf("passwords: this console's secret could not be read: saving unavailable");
			return false;
		}
		s_enabled = true;
		return true;
	}

	passwords_release();
	cred_store_clear(&s_store);
	s_enabled = false;
	remove_file();
	ok = !file_exists();
	diag_logf("passwords: saving off, %s", ok ? "saved passwords deleted" : "COULD NOT DELETE " CREDENTIALS_PATH);
	return ok;
}

bool passwords_saved(const profile *p)
{
	return s_enabled && cred_store_find(&s_store, p->host, p->port, p->user) != NULL;
}

password_lookup passwords_get(const profile *p, char *out, size_t size)
{
	cred_key key;
	cred_result result = CRED_NONE;

	if (size > 0) {
		out[0] = '\0';
	}
	if (!passwords_saved(p)) {
		return PASSWORD_NONE;
	}
	if (derive(&s_store, &key)) {
		result = cred_store_get(&s_store, &key, p->host, p->port, p->user, out, size);
	} else {
		result = CRED_BROKEN;
	}
	cred_wipe(&key, sizeof(key));
	if (result == CRED_OK) {
		diag_logf("passwords: using the saved password for %s@%s:%u", p->user, p->host, p->port);
		return PASSWORD_FOUND;
	}
	cred_wipe(out, size);
	if (result == CRED_BROKEN) {
		/* Asked for instead; a new one saved replaces it in the file. */
		cred_store_remove(&s_store, p->host, p->port, p->user);
		diag_logf("passwords: the saved password for %s@%s:%u could not be opened: asking for it", p->user, p->host,
			p->port);
		return PASSWORD_BROKEN;
	}
	return PASSWORD_NONE;
}

bool passwords_hold(const profile *p, const char *password)
{
	cred_key key;
	bool ok;

	passwords_release();
	if (!s_enabled || p->user[0] == '\0') {
		return false;
	}
	ok = cred_store_salt(&s_store) && derive(&s_store, &key) &&
		cred_seal(&s_store, &key, p->host, p->port, p->user, password, &s_pending);
	cred_wipe(&key, sizeof(key));
	s_holding = ok;
	if (!ok) {
		diag_logf("passwords: could not seal the password for %s@%s:%u", p->user, p->host, p->port);
	}
	return ok;
}

bool passwords_holding(void)
{
	return s_holding;
}

bool passwords_commit(void)
{
	bool ok;

	if (!s_holding) {
		return false;
	}
	s_next = s_store;
	ok = s_enabled && cred_store_put(&s_next, &s_pending);
	if (ok) {
		ok = save_next();
	} else {
		cred_wipe(&s_next, sizeof(s_next));
	}
	diag_logf("passwords: password for %s@%s:%u %s", s_pending.user, s_pending.host, s_pending.port,
		ok ? "saved" : "NOT saved");
	passwords_release();
	return ok;
}

void passwords_release(void)
{
	cred_wipe(&s_pending, sizeof(s_pending));
	s_holding = false;
}

bool passwords_forget(const profile *p)
{
	if (s_holding && s_pending.port == p->port && strcmp(s_pending.host, p->host) == 0 &&
		strcmp(s_pending.user, p->user) == 0) {
		passwords_release();
	}
	if (!s_enabled || cred_store_find(&s_store, p->host, p->port, p->user) == NULL) {
		return false;
	}
	s_next = s_store;
	cred_store_remove(&s_next, p->host, p->port, p->user);
	if (!save_next()) {
		return false;
	}
	diag_logf("passwords: password for %s@%s:%u forgotten", p->user, p->host, p->port);
	return true;
}
