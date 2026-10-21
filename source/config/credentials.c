/*
 * Saved passwords (T19): the file format in config/credentials.h, and the
 * sealing, with OpenSSL's AES-256-GCM, HKDF-SHA-256 and DRBG.
 *
 * What is authenticated with each entry, besides its ciphertext:
 *
 *   "3DSRDPPW" 1 salt  u8 length, host  u16 port  u8 length, user
 *
 * so an entry opens only in its own file (the salt), for its own host,
 * port and user name.
 */
#include <stdio.h>
#include <string.h>

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/rand.h>

#include "config/config_file.h"
#include "config/credentials.h"

#define MAGIC "3DSRDPPW"
#define MAGIC_SIZE 8
#define VERSION 1
#define HEADER_SIZE (MAGIC_SIZE + 4 + CRED_SALT_SIZE)
#define ENTRY_MAX (1 + PROFILE_HOST_MAX + 2 + 1 + PROFILE_USER_MAX + CRED_NONCE_SIZE + CRED_SECRET_MAX + CRED_TAG_SIZE)
#define FILE_MAX (HEADER_SIZE + CRED_MAX * ENTRY_MAX)
#define AAD_MAX (MAGIC_SIZE + 1 + CRED_SALT_SIZE + 1 + PROFILE_HOST_MAX + 2 + 1 + PROFILE_USER_MAX)

/* What the key is for: a key derived for anything else is a different one. */
static const char s_info[] = "3ds-rdp saved passwords v1";

/* Not secret, but too large for the main thread's stack. One load or save at a time. */
static u8 s_file[FILE_MAX + 1];

void cred_wipe(void *buffer, size_t size)
{
	OPENSSL_cleanse(buffer, size);
}

void cred_store_init(cred_store *store)
{
	memset(store, 0, sizeof(*store));
}

void cred_store_clear(cred_store *store)
{
	cred_wipe(store, sizeof(*store));
}

bool cred_store_salt(cred_store *store)
{
	if (store->salted) {
		return true;
	}
	if (RAND_bytes(store->salt, sizeof(store->salt)) != 1) {
		return false;
	}
	store->salted = true;
	return true;
}

static bool host_ok(const char *host)
{
	return config_host_valid(host, PROFILE_HOST_MAX);
}

static bool user_ok(const char *user)
{
	return user[0] != '\0' && profile_user_valid(user);
}

/* --- File ------------------------------------------------------------------- */

static void put_text(u8 *out, size_t *at, const char *text)
{
	size_t len = strlen(text);

	out[(*at)++] = (u8)len;
	memcpy(out + *at, text, len);
	*at += len;
}

static void put_u16(u8 *out, size_t *at, u16 value)
{
	out[(*at)++] = (u8)(value >> 8);
	out[(*at)++] = (u8)value;
}

/* A length-prefixed string of 1 to max - 1 bytes into out (max bytes). */
static bool get_text(const u8 *in, size_t size, size_t *at, char *out, size_t max)
{
	size_t len;

	if (*at >= size) {
		return false;
	}
	len = in[(*at)++];
	if (len == 0 || len >= max || size - *at < len) {
		return false;
	}
	memcpy(out, in + *at, len);
	out[len] = '\0';
	*at += len;
	/* A NUL inside would be cut off here and sealed differently. */
	return strlen(out) == len;
}

static bool get_bytes(const u8 *in, size_t size, size_t *at, u8 *out, size_t len)
{
	if (*at > size || size - *at < len) {
		return false;
	}
	memcpy(out, in + *at, len);
	*at += len;
	return true;
}

static bool get_entry(const u8 *in, size_t size, size_t *at, cred_entry *e)
{
	u8 port[2];

	memset(e, 0, sizeof(*e));
	if (!get_text(in, size, at, e->host, sizeof(e->host)) || !get_bytes(in, size, at, port, sizeof(port)) ||
		!get_text(in, size, at, e->user, sizeof(e->user)) ||
		!get_bytes(in, size, at, e->nonce, sizeof(e->nonce)) ||
		!get_bytes(in, size, at, e->cipher, sizeof(e->cipher)) || !get_bytes(in, size, at, e->tag, sizeof(e->tag))) {
		return false;
	}
	e->port = (u16)((port[0] << 8) | port[1]);
	return e->port != 0 && host_ok(e->host) && user_ok(e->user);
}

bool cred_store_load(cred_store *store, const char *path, size_t *skipped)
{
	FILE *file;
	size_t size;
	size_t at = HEADER_SIZE;
	size_t count;
	size_t dropped = 0;
	cred_entry entry;

	cred_store_init(store);
	if (skipped != NULL) {
		*skipped = 0;
	}
	file = config_open_read(path);
	if (file == NULL) {
		return false;
	}
	size = fread(s_file, 1, sizeof(s_file), file);
	fclose(file);

	if (size < HEADER_SIZE || size > FILE_MAX || memcmp(s_file, MAGIC, MAGIC_SIZE) != 0 ||
		s_file[MAGIC_SIZE] != VERSION || s_file[MAGIC_SIZE + 2] != 0 || s_file[MAGIC_SIZE + 3] != 0) {
		return false;
	}
	count = s_file[MAGIC_SIZE + 1];
	memcpy(store->salt, s_file + MAGIC_SIZE + 4, CRED_SALT_SIZE);
	store->salted = true;

	for (size_t i = 0; i < count; i++) {
		if (!get_entry(s_file, size, &at, &entry)) {
			/* Without its lengths the rest cannot be found. */
			dropped += count - i;
			break;
		}
		if (store->count >= CRED_MAX || cred_store_find(store, entry.host, entry.port, entry.user) != NULL) {
			dropped++;
			continue;
		}
		store->items[store->count++] = entry;
	}
	/* More than the header said: something was added by hand. */
	if (dropped == 0 && at < size) {
		dropped++;
	}
	if (skipped != NULL) {
		*skipped = dropped;
	}
	return true;
}

bool cred_store_save(const cred_store *store, const char *path)
{
	size_t at = 0;

	if (!store->salted || store->count > CRED_MAX) {
		return false;
	}
	memcpy(s_file, MAGIC, MAGIC_SIZE);
	at = MAGIC_SIZE;
	s_file[at++] = VERSION;
	s_file[at++] = (u8)store->count;
	s_file[at++] = 0;
	s_file[at++] = 0;
	memcpy(s_file + at, store->salt, CRED_SALT_SIZE);
	at += CRED_SALT_SIZE;

	for (size_t i = 0; i < store->count; i++) {
		const cred_entry *e = &store->items[i];

		put_text(s_file, &at, e->host);
		put_u16(s_file, &at, e->port);
		put_text(s_file, &at, e->user);
		memcpy(s_file + at, e->nonce, CRED_NONCE_SIZE);
		at += CRED_NONCE_SIZE;
		memcpy(s_file + at, e->cipher, CRED_SECRET_MAX);
		at += CRED_SECRET_MAX;
		memcpy(s_file + at, e->tag, CRED_TAG_SIZE);
		at += CRED_TAG_SIZE;
	}
	return config_write_atomic(path, (const char *)s_file, at);
}

/* --- Keys and sealing ------------------------------------------------------- */

bool cred_derive_key(const cred_store *store, const u8 *secret, size_t secret_size, cred_key *key)
{
	EVP_KDF *kdf;
	EVP_KDF_CTX *ctx;
	OSSL_PARAM params[5];
	bool ok = false;

	if (!store->salted || secret_size == 0) {
		return false;
	}
	kdf = EVP_KDF_fetch(NULL, OSSL_KDF_NAME_HKDF, NULL);
	ctx = kdf != NULL ? EVP_KDF_CTX_new(kdf) : NULL;
	EVP_KDF_free(kdf);
	if (ctx == NULL) {
		return false;
	}
	params[0] = OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, (char *)"SHA256", 0);
	params[1] = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, (void *)secret, secret_size);
	params[2] = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, (void *)store->salt, CRED_SALT_SIZE);
	params[3] = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_INFO, (void *)s_info, sizeof(s_info) - 1);
	params[4] = OSSL_PARAM_construct_end();
	ok = EVP_KDF_derive(ctx, key->bytes, sizeof(key->bytes), params) == 1;
	EVP_KDF_CTX_free(ctx);
	if (!ok) {
		cred_wipe(key, sizeof(*key));
	}
	return ok;
}

static size_t make_aad(const cred_store *store, const char *host, u16 port, const char *user, u8 *aad)
{
	size_t at = 0;

	memcpy(aad, MAGIC, MAGIC_SIZE);
	at = MAGIC_SIZE;
	aad[at++] = VERSION;
	memcpy(aad + at, store->salt, CRED_SALT_SIZE);
	at += CRED_SALT_SIZE;
	put_text(aad, &at, host);
	put_u16(aad, &at, port);
	put_text(aad, &at, user);
	return at;
}

bool cred_seal(const cred_store *store, const cred_key *key, const char *host, u16 port, const char *user,
	const char *password, cred_entry *entry)
{
	u8 plain[CRED_SECRET_MAX];
	u8 aad[AAD_MAX];
	size_t aad_size;
	size_t len = strnlen(password, CRED_SECRET_MAX);
	EVP_CIPHER_CTX *ctx;
	int n = 0;
	int tail = 0;
	bool ok;

	if (!store->salted || !host_ok(host) || port == 0 || !user_ok(user) || len == 0 || len >= CRED_SECRET_MAX) {
		return false;
	}

	memset(entry, 0, sizeof(*entry));
	snprintf(entry->host, sizeof(entry->host), "%s", host);
	entry->port = port;
	snprintf(entry->user, sizeof(entry->user), "%s", user);
	if (RAND_bytes(entry->nonce, sizeof(entry->nonce)) != 1) {
		return false;
	}

	/* Padded with zeros: every entry is the same size whatever the password's length. */
	memset(plain, 0, sizeof(plain));
	memcpy(plain, password, len);
	aad_size = make_aad(store, host, port, user, aad);

	ctx = EVP_CIPHER_CTX_new();
	ok = ctx != NULL && EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) == 1 &&
		EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, CRED_NONCE_SIZE, NULL) == 1 &&
		EVP_EncryptInit_ex(ctx, NULL, NULL, key->bytes, entry->nonce) == 1 &&
		EVP_EncryptUpdate(ctx, NULL, &n, aad, (int)aad_size) == 1 &&
		EVP_EncryptUpdate(ctx, entry->cipher, &n, plain, (int)sizeof(plain)) == 1 && n == (int)sizeof(plain) &&
		EVP_EncryptFinal_ex(ctx, entry->cipher + n, &tail) == 1 && tail == 0 &&
		EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, CRED_TAG_SIZE, entry->tag) == 1;
	/* Freeing the context clears its key schedule. */
	EVP_CIPHER_CTX_free(ctx);
	cred_wipe(plain, sizeof(plain));
	if (!ok) {
		cred_wipe(entry, sizeof(*entry));
	}
	return ok;
}

cred_result cred_open(const cred_store *store, const cred_key *key, const cred_entry *entry, char *out,
	size_t size)
{
	u8 plain[CRED_SECRET_MAX];
	u8 aad[AAD_MAX];
	u8 tag[CRED_TAG_SIZE];
	size_t aad_size;
	size_t len;
	EVP_CIPHER_CTX *ctx;
	int n = 0;
	int tail = 0;
	bool ok;

	if (size > 0) {
		out[0] = '\0';
	}
	if (!store->salted || size < CRED_SECRET_MAX || !host_ok(entry->host) || !user_ok(entry->user)) {
		return CRED_BROKEN;
	}
	aad_size = make_aad(store, entry->host, entry->port, entry->user, aad);
	memcpy(tag, entry->tag, sizeof(tag));

	ctx = EVP_CIPHER_CTX_new();
	ok = ctx != NULL && EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) == 1 &&
		EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, CRED_NONCE_SIZE, NULL) == 1 &&
		EVP_DecryptInit_ex(ctx, NULL, NULL, key->bytes, entry->nonce) == 1 &&
		EVP_DecryptUpdate(ctx, NULL, &n, aad, (int)aad_size) == 1 &&
		EVP_DecryptUpdate(ctx, plain, &n, entry->cipher, CRED_SECRET_MAX) == 1 && n == CRED_SECRET_MAX &&
		EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, CRED_TAG_SIZE, tag) == 1 &&
		/* The tag is checked here: nothing decrypted is used unless it matches. */
		EVP_DecryptFinal_ex(ctx, plain + n, &tail) == 1;
	EVP_CIPHER_CTX_free(ctx);

	if (ok) {
		/* The padding is all zeros, after at least one byte of password. */
		len = strnlen((const char *)plain, sizeof(plain));
		ok = len > 0 && len < sizeof(plain);
		for (size_t i = len; ok && i < sizeof(plain); i++) {
			ok = plain[i] == 0;
		}
	}
	if (ok) {
		memcpy(out, plain, len + 1);
	}
	cred_wipe(plain, sizeof(plain));
	return ok ? CRED_OK : CRED_BROKEN;
}

/* --- The list ------------------------------------------------------------- */

const cred_entry *cred_store_find(const cred_store *store, const char *host, u16 port, const char *user)
{
	for (size_t i = 0; i < store->count; i++) {
		const cred_entry *e = &store->items[i];

		if (e->port == port && strcmp(e->host, host) == 0 && strcmp(e->user, user) == 0) {
			return e;
		}
	}
	return NULL;
}

bool cred_store_put(cred_store *store, const cred_entry *entry)
{
	cred_entry *slot = (cred_entry *)cred_store_find(store, entry->host, entry->port, entry->user);

	if (slot == NULL) {
		if (store->count >= CRED_MAX) {
			return false;
		}
		slot = &store->items[store->count++];
	}
	*slot = *entry;
	return true;
}

bool cred_store_set(cred_store *store, const cred_key *key, const char *host, u16 port, const char *user,
	const char *password)
{
	cred_entry entry;
	bool ok = cred_seal(store, key, host, port, user, password, &entry) && cred_store_put(store, &entry);

	cred_wipe(&entry, sizeof(entry));
	return ok;
}

cred_result cred_store_get(const cred_store *store, const cred_key *key, const char *host, u16 port,
	const char *user, char *out, size_t size)
{
	const cred_entry *entry = cred_store_find(store, host, port, user);

	if (entry == NULL) {
		if (size > 0) {
			out[0] = '\0';
		}
		return CRED_NONE;
	}
	return cred_open(store, key, entry, out, size);
}

static void remove_at(cred_store *store, size_t index)
{
	memmove(&store->items[index], &store->items[index + 1], (store->count - index - 1) * sizeof(store->items[0]));
	store->count--;
	cred_wipe(&store->items[store->count], sizeof(store->items[0]));
}

bool cred_store_remove(cred_store *store, const char *host, u16 port, const char *user)
{
	const cred_entry *entry = cred_store_find(store, host, port, user);

	if (entry == NULL) {
		return false;
	}
	remove_at(store, (size_t)(entry - store->items));
	return true;
}

size_t cred_store_verify(cred_store *store, const cred_key *key)
{
	char plain[CRED_SECRET_MAX];
	size_t dropped = 0;

	for (size_t i = 0; i < store->count;) {
		if (cred_open(store, key, &store->items[i], plain, sizeof(plain)) == CRED_OK) {
			i++;
		} else {
			remove_at(store, i);
			dropped++;
		}
	}
	cred_wipe(plain, sizeof(plain));
	return dropped;
}
