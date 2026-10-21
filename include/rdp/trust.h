#ifndef RDP_TRUST_H
#define RDP_TRUST_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * Server certificate decisions (T13). FreeRDP asks the client only about a
 * certificate it could not verify itself (no chain to a trusted CA, or a
 * name that does not match). The client then checks it again with OpenSSL
 * to say why (rdp_cert.c), and decides here:
 *
 * - The certificate the user accepted earlier in this run, or saved: accepted
 *   without a prompt, unless it has since expired (asked again).
 * - A different certificate for a host and port accepted or saved before:
 *   a changed certificate, rejected without a prompt. Only forgetting the
 *   old one (rdp_trust_forget()) lets the new one be offered.
 * - Anything else: the user is asked. A certificate outside its validity
 *   dates, or with another fault, can be accepted for this run but never
 *   saved.
 *
 * Saved decisions are fingerprints in KNOWN_HOSTS_PATH (config/known_hosts.h);
 * the ones for this run only are kept in memory. Thread-safe: the
 * connection thread looks up and adds, the main thread lists and forgets.
 */

/* What is wrong with a certificate: our OpenSSL check, plus FreeRDP's name check. */
#define RDP_CERT_SELF_SIGNED 0x01
#define RDP_CERT_UNKNOWN_ISSUER 0x02 /* no chain to a CA in RDP_CA_FILE */
#define RDP_CERT_EXPIRED 0x04
#define RDP_CERT_NOT_YET_VALID 0x08
#define RDP_CERT_NAME_MISMATCH 0x10
#define RDP_CERT_OTHER 0x20 /* any other verification error: see the log */
#define RDP_CERT_VALIDITY (RDP_CERT_EXPIRED | RDP_CERT_NOT_YET_VALID)
/* Faults that rule out saving the decision. */
#define RDP_CERT_NO_SAVE (RDP_CERT_VALIDITY | RDP_CERT_OTHER)

/*
 * Optional CA certificates (PEM) the client trusts, next to the log. Without
 * the file no certificate chain verifies, so every host reaches the prompt.
 */
#define RDP_CA_FILE "/3ds/3ds-rdp/ca-certs.pem"

typedef enum {
	RDP_TRUST_NONE,  /* nothing known for this host and port */
	RDP_TRUST_RUN,   /* accepted earlier in this run, in memory */
	RDP_TRUST_SAVED, /* saved in KNOWN_HOSTS_PATH */
} rdp_trust_kind;

typedef enum {
	RDP_TRUST_ACCEPT,         /* the certificate known for this host: no prompt */
	RDP_TRUST_ASK,            /* the user decides */
	RDP_TRUST_REJECT_CHANGED, /* a different one is known: rejected, no prompt */
} rdp_trust_action;

/*
 * The decision for a certificate with fingerprint fp and the given
 * problems, when kind (with known_fp) is what is on record for its host
 * and port. *can_save says whether the prompt may offer to save it.
 */
rdp_trust_action rdp_trust_decide(rdp_trust_kind kind, const char *known_fp, const char *fp, u32 problems,
	bool *can_save);

/* "self-signed, name mismatch, EXPIRED"; "none" for 0. */
const char *rdp_cert_problems_text(u32 problems, char *out, size_t size);

/* Load the saved decisions. Main thread, at start; again to re-read the file. */
void rdp_trust_init(void);

/* What is on record for host:port; its fingerprint into fp unless NONE. */
rdp_trust_kind rdp_trust_lookup(const char *host, u16 port, char *fp, size_t size);

/*
 * The user accepted the certificate: for this run, or saved as well. False
 * if saving failed (the file or the list is full); it is then still
 * accepted for this run.
 */
bool rdp_trust_accept(const char *host, u16 port, const char *fp, bool save);

/* Drop what is on record for host:port, saved or not. True if there was something. */
bool rdp_trust_forget(const char *host, u16 port);

#endif
