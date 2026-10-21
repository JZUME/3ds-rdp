/*
 * Why a server certificate is not trusted (T13). FreeRDP's own check only
 * says whether it passed; the prompt needs to say what is wrong, so the
 * chain is verified again here with a callback that notes each error and
 * carries on, which also finds a certificate that is both self-signed and
 * expired.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <openssl/asn1.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
#include <openssl/x509v3.h>

#include "rdp/trust.h"
#include "rdp_cert.h"

typedef struct {
	u32 problems;
	char *error;
	size_t error_size;
} verify_notes;

static int s_notes_index = -1;

static u32 problem_for(int error)
{
	switch (error) {
	case X509_V_ERR_CERT_HAS_EXPIRED:
		return RDP_CERT_EXPIRED;
	case X509_V_ERR_CERT_NOT_YET_VALID:
		return RDP_CERT_NOT_YET_VALID;
	case X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT:
		return RDP_CERT_SELF_SIGNED;
	case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:
	case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT:
	case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY:
	case X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE:
	case X509_V_ERR_CERT_UNTRUSTED:
		return RDP_CERT_UNKNOWN_ISSUER;
	default:
		return RDP_CERT_OTHER;
	}
}

/* Note the error and go on: the next check may find another. */
static int verify_cb(int ok, X509_STORE_CTX *ctx)
{
	verify_notes *notes = X509_STORE_CTX_get_ex_data(ctx, s_notes_index);
	int error;

	if (ok || notes == NULL) {
		return ok;
	}
	error = X509_STORE_CTX_get_error(ctx);
	notes->problems |= problem_for(error);
	if (notes->error[0] == '\0') {
		snprintf(notes->error, notes->error_size, "%s (depth %d)", X509_verify_cert_error_string(error),
			X509_STORE_CTX_get_error_depth(ctx));
	}
	return 1;
}

static void name_text(const X509_NAME *name, char *out, size_t size)
{
	BIO *bio = BIO_new(BIO_s_mem());
	int n = 0;

	out[0] = '\0';
	if (bio == NULL) {
		return;
	}
	if (X509_NAME_print_ex(bio, name, 0, XN_FLAG_RFC2253 & ~ASN1_STRFLGS_ESC_MSB) >= 0) {
		n = BIO_read(bio, out, (int)size - 1);
	}
	out[n > 0 ? n : 0] = '\0';
	BIO_free(bio);
}

static void common_name(const X509_NAME *name, char *out, size_t size)
{
	int index = X509_NAME_get_index_by_NID(name, NID_commonName, -1);
	unsigned char *utf8 = NULL;
	X509_NAME_ENTRY *entry;

	out[0] = '\0';
	entry = index >= 0 ? X509_NAME_get_entry(name, index) : NULL;
	if (entry != NULL && ASN1_STRING_to_UTF8(&utf8, X509_NAME_ENTRY_get_data(entry)) >= 0) {
		snprintf(out, size, "%s", (const char *)utf8);
		OPENSSL_free(utf8);
	}
}

static void date_text(const ASN1_TIME *when, char *out, size_t size)
{
	struct tm tm;

	if (when == NULL || ASN1_TIME_to_tm(when, &tm) != 1 || strftime(out, size, "%Y-%m-%d %H:%M UTC", &tm) == 0) {
		snprintf(out, size, "?");
	}
}

static bool fingerprint(X509 *cert, char *out, size_t size)
{
	unsigned char md[EVP_MAX_MD_SIZE];
	unsigned int length = 0;
	size_t used = 0;

	if (X509_digest(cert, EVP_sha256(), md, &length) != 1 || length * 3 > size) {
		return false;
	}
	for (unsigned int i = 0; i < length; i++) {
		used += (size_t)snprintf(out + used, size - used, "%s%02x", i ? ":" : "", md[i]);
	}
	return true;
}

/* Is there a file? X509_STORE_load_file() would only report a missing one as an error. */
static bool file_exists(const char *path)
{
	FILE *file = path != NULL ? fopen(path, "r") : NULL;

	if (file == NULL) {
		return false;
	}
	fclose(file);
	return true;
}

static void verify(X509 *leaf, STACK_OF(X509) *chain, const char *ca_file, rdp_cert_facts *out)
{
	verify_notes notes = { 0, out->error, sizeof(out->error) };
	X509_STORE *store = X509_STORE_new();
	X509_STORE_CTX *ctx = X509_STORE_CTX_new();
	int rc = 0;

	if (s_notes_index < 0) {
		s_notes_index = X509_STORE_CTX_get_ex_new_index(0, NULL, NULL, NULL, NULL);
	}
	if (store == NULL || ctx == NULL || s_notes_index < 0) {
		snprintf(out->error, sizeof(out->error), "verification not set up");
		out->problems |= RDP_CERT_OTHER;
		goto done;
	}
	if (file_exists(ca_file) && X509_STORE_load_file(store, ca_file) != 1) {
		snprintf(out->error, sizeof(out->error), "CA file not read");
	}
	if (X509_STORE_CTX_init(ctx, store, leaf, chain) != 1 ||
		X509_STORE_CTX_set_purpose(ctx, X509_PURPOSE_SSL_SERVER) != 1 ||
		X509_STORE_CTX_set_ex_data(ctx, s_notes_index, &notes) != 1) {
		snprintf(out->error, sizeof(out->error), "verification not set up");
		out->problems |= RDP_CERT_OTHER;
		goto done;
	}
	X509_STORE_CTX_set_verify_cb(ctx, verify_cb);
	rc = X509_verify_cert(ctx);
	out->problems |= notes.problems;
	/* Failed without saying why through the callback. */
	if (rc != 1 && notes.problems == 0) {
		int error = X509_STORE_CTX_get_error(ctx);

		out->problems |= problem_for(error);
		snprintf(out->error, sizeof(out->error), "%s", X509_verify_cert_error_string(error));
	}

done:
	X509_STORE_CTX_free(ctx);
	X509_STORE_free(store);
	ERR_clear_error();
}

bool rdp_cert_inspect(const char *pem, size_t length, const char *ca_file, rdp_cert_facts *out)
{
	STACK_OF(X509) *chain = NULL;
	X509 *leaf = NULL;
	X509 *next;
	BIO *bio;
	bool ok = false;

	memset(out, 0, sizeof(*out));
	if (pem == NULL || length == 0 || length > 64 * 1024) {
		return false;
	}
	bio = BIO_new_mem_buf(pem, (int)length);
	if (bio == NULL) {
		return false;
	}
	leaf = PEM_read_bio_X509(bio, NULL, NULL, NULL);
	chain = sk_X509_new_null();
	if (leaf == NULL || chain == NULL) {
		goto done;
	}
	while ((next = PEM_read_bio_X509(bio, NULL, NULL, NULL)) != NULL) {
		if (!sk_X509_push(chain, next)) {
			X509_free(next);
			goto done;
		}
	}
	if (!fingerprint(leaf, out->sha256, sizeof(out->sha256))) {
		goto done;
	}
	common_name(X509_get_subject_name(leaf), out->common_name, sizeof(out->common_name));
	name_text(X509_get_subject_name(leaf), out->subject, sizeof(out->subject));
	name_text(X509_get_issuer_name(leaf), out->issuer, sizeof(out->issuer));
	date_text(X509_get0_notBefore(leaf), out->not_before, sizeof(out->not_before));
	date_text(X509_get0_notAfter(leaf), out->not_after, sizeof(out->not_after));
	verify(leaf, chain, ca_file, out);
	ok = true;

done:
	sk_X509_pop_free(chain, X509_free);
	X509_free(leaf);
	BIO_free(bio);
	ERR_clear_error();
	return ok;
}
