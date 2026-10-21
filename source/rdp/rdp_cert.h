#ifndef RDP_RDP_CERT_H
#define RDP_RDP_CERT_H

/*
 * A server certificate taken apart with OpenSSL (T13), for the prompt and
 * the trust decision. Private to source/rdp/. Uses only OpenSSL, so
 * tests/config-host runs it on Linux against certificates it makes.
 */

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

#include "config/known_hosts.h"
#include "rdp/rdp.h"

#define RDP_CERT_DATE_MAX 24

typedef struct {
	/* RDP_CERT_* found by verifying the chain; not the name, which FreeRDP checks. */
	u32 problems;
	char sha256[KNOWN_FINGERPRINT_MAX]; /* of the server's own certificate, as FreeRDP prints it */
	char common_name[RDP_NAME_MAX];
	char subject[RDP_NAME_MAX];
	char issuer[RDP_NAME_MAX];
	char not_before[RDP_CERT_DATE_MAX]; /* "2026-04-01 12:00 UTC" */
	char not_after[RDP_CERT_DATE_MAX];
	char error[64]; /* the first verification error in OpenSSL's words, for the log */
} rdp_cert_facts;

/*
 * pem is the server's certificate followed by any chain it sent, as FreeRDP
 * hands it to VerifyX509Certificate. The chain is verified for a TLS server
 * against the CA certificates in ca_file (NULL or a missing file: none),
 * at the current time, and every error found is recorded, not just the
 * first. False if no certificate could be read.
 */
bool rdp_cert_inspect(const char *pem, size_t length, const char *ca_file, rdp_cert_facts *out);

#endif
