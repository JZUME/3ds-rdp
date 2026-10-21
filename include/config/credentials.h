#ifndef CONFIG_CREDENTIALS_H
#define CONFIG_CREDENTIALS_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

#include "config/profiles.h"

/*
 * Saved passwords (T19), encrypted, in their own file: never in
 * profiles.cfg. Each entry is one password for a host, port and user name,
 * sealed with AES-256-GCM under a key derived with HKDF-SHA-256 from a
 * console-unique secret and the file's random salt. The host, port and
 * user name are the authenticated data, so an entry moved to another host
 * or user fails to open. The password is padded to CRED_SECRET_MAX bytes
 * before it is sealed, so the file does not give away its length.
 *
 * The file (binary, all integers big-endian):
 *
 *   "3DSRDPPW"  magic, 8 bytes
 *   u8 1        version
 *   u8 count    entries that follow, at most CRED_MAX
 *   u8 0, 0     reserved
 *   salt        CRED_SALT_SIZE random bytes, new for each file
 *   count times:
 *     u8 length, host     (no terminator)
 *     u16 port
 *     u8 length, user     (no terminator)
 *     nonce               CRED_NONCE_SIZE random bytes, new for each seal
 *     ciphertext          CRED_SECRET_MAX bytes
 *     tag                 CRED_TAG_SIZE bytes
 *
 * Built only with OpenSSL: the FreeRDP build and tests/config-host. No
 * function here logs or keeps a password, and every buffer that held one
 * or a key is cleared before it is released.
 */

/* tests/config-host points it elsewhere. */
#ifndef CREDENTIALS_PATH
#define CREDENTIALS_PATH "sdmc:/3ds/3ds-rdp/credentials.bin"
#endif

/* One per profile, with room for entries the profiles no longer match. */
#define CRED_MAX 16
#define CRED_KEY_SIZE 32
#define CRED_SALT_SIZE 16
#define CRED_NONCE_SIZE 12
#define CRED_TAG_SIZE 16
/* A password is at most CRED_SECRET_MAX - 1 bytes; it is sealed padded with zeros to CRED_SECRET_MAX. */
#define CRED_SECRET_MAX 128

typedef struct {
	u8 bytes[CRED_KEY_SIZE];
} cred_key;

typedef struct {
	char host[PROFILE_HOST_MAX];
	u16 port;
	char user[PROFILE_USER_MAX];
	u8 nonce[CRED_NONCE_SIZE];
	u8 cipher[CRED_SECRET_MAX];
	u8 tag[CRED_TAG_SIZE];
} cred_entry;

typedef struct {
	bool salted; /* salt is set: loaded from the file, or made by cred_store_salt() */
	u8 salt[CRED_SALT_SIZE];
	size_t count;
	cred_entry items[CRED_MAX];
} cred_store;

typedef enum {
	CRED_NONE,   /* nothing saved for that host, port and user */
	CRED_OK,
	CRED_BROKEN, /* an entry is there but does not open: another console's key, or changed */
} cred_result;

/* Clear a buffer that held a secret; not optimised away. */
void cred_wipe(void *buffer, size_t size);

/* Empty, without a salt. */
void cred_store_init(cred_store *store);

/* Give an empty store a fresh random salt if it has none. False if there is no randomness. */
bool cred_store_salt(cred_store *store);

/*
 * Replace store with what path holds. False, with an empty store without
 * a salt, if the file is missing or its header is not ours. Entries that
 * are not well formed end the read; they and any after them are counted
 * in *skipped if it is not NULL, as are second entries for the same host,
 * port and user. Nothing is decrypted here.
 */
bool cred_store_load(cred_store *store, const char *path, size_t *skipped);
/* Through config_write_atomic(). False for a store without a salt. */
bool cred_store_save(const cred_store *store, const char *path);

/* HKDF-SHA-256 of the console secret with the store's salt. False without a salt. */
bool cred_derive_key(const cred_store *store, const u8 *secret, size_t secret_size, cred_key *key);

/*
 * Seal password for host, port and user into entry, with a fresh nonce.
 * False if any of them is invalid (the password must be 1 to
 * CRED_SECRET_MAX - 1 bytes) or the store has no salt.
 */
bool cred_seal(const cred_store *store, const cred_key *key, const char *host, u16 port, const char *user,
	const char *password, cred_entry *entry);

/* Open entry into out (at least CRED_SECRET_MAX bytes). CRED_BROKEN if it does not authenticate. */
cred_result cred_open(const cred_store *store, const cred_key *key, const cred_entry *entry, char *out,
	size_t size);

/* Host and user compared exactly: they are part of what is sealed. */
const cred_entry *cred_store_find(const cred_store *store, const char *host, u16 port, const char *user);

/* Add, or replace the entry for the same host, port and user. False if the store is full. */
bool cred_store_put(cred_store *store, const cred_entry *entry);

/* cred_seal() then cred_store_put(). */
bool cred_store_set(cred_store *store, const cred_key *key, const char *host, u16 port, const char *user,
	const char *password);

/* cred_store_find() then cred_open(); CRED_NONE if there is no entry. */
cred_result cred_store_get(const cred_store *store, const cred_key *key, const char *host, u16 port,
	const char *user, char *out, size_t size);

/* True if there was an entry. */
bool cred_store_remove(cred_store *store, const char *host, u16 port, const char *user);

/* Drop every entry that does not open with key; the number dropped. */
size_t cred_store_verify(cred_store *store, const cred_key *key);

/* Every entry gone and the memory cleared; the salt too. */
void cred_store_clear(cred_store *store);

#endif
