/*
 * Server certificate decisions (T13): the rules in rdp/trust.h, the
 * certificates accepted in this run (memory only) and the saved ones
 * (config/known_hosts.c). Built in both builds, so the Hosts tab can show
 * and forget saved certificates without FreeRDP.
 */
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "config/known_hosts.h"
#include "diag/diag.h"
#include "rdp/trust.h"

/* Certificates accepted for this run only. */
#define RUN_MAX 8

static LightLock s_lock;
static bool s_ready;
static known_hosts s_saved;
/* The list as it will be once saved: static, as it is too large for the main thread's stack. Under s_lock. */
static known_hosts s_next;
static known_host s_run[RUN_MAX];
static size_t s_run_next;

rdp_trust_action rdp_trust_decide(rdp_trust_kind kind, const char *known_fp, const char *fp, u32 problems,
	bool *can_save)
{
	*can_save = (problems & RDP_CERT_NO_SAVE) == 0;
	if (kind == RDP_TRUST_NONE) {
		return RDP_TRUST_ASK;
	}
	if (!known_fingerprint_equal(known_fp, fp)) {
		*can_save = false;
		return RDP_TRUST_REJECT_CHANGED;
	}
	/* The same certificate, but it was inside its dates when it was accepted. */
	return (problems & RDP_CERT_VALIDITY) != 0 ? RDP_TRUST_ASK : RDP_TRUST_ACCEPT;
}

const char *rdp_cert_problems_text(u32 problems, char *out, size_t size)
{
	static const struct {
		u32 bit;
		const char *text;
	} names[] = {
		{ RDP_CERT_EXPIRED, "EXPIRED" },
		{ RDP_CERT_NOT_YET_VALID, "NOT YET VALID" },
		{ RDP_CERT_SELF_SIGNED, "self-signed" },
		{ RDP_CERT_UNKNOWN_ISSUER, "unknown issuer" },
		{ RDP_CERT_NAME_MISMATCH, "name mismatch" },
		{ RDP_CERT_OTHER, "other error" },
	};
	size_t used = 0;

	if (size == 0) {
		return out;
	}
	out[0] = '\0';
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		int n;

		if ((problems & names[i].bit) == 0) {
			continue;
		}
		n = snprintf(out + used, size - used, "%s%s", used ? ", " : "", names[i].text);
		if (n < 0 || (size_t)n >= size - used) {
			break;
		}
		used += (size_t)n;
	}
	if (used == 0) {
		snprintf(out, size, "none");
	}
	return out;
}

void rdp_trust_init(void)
{
	size_t skipped = 0;

	if (!s_ready) {
		LightLock_Init(&s_lock);
		s_ready = true;
	}
	LightLock_Lock(&s_lock);
	known_hosts_load(&s_saved, KNOWN_HOSTS_PATH, &skipped);
	LightLock_Unlock(&s_lock);
	diag_logf("known hosts: %lu saved certificate%s%s", (unsigned long)s_saved.count, s_saved.count == 1 ? "" : "s",
		skipped ? ", invalid lines skipped" : "");
}

static known_host *find_run(const char *host, u16 port)
{
	for (size_t i = 0; i < RUN_MAX; i++) {
		if (s_run[i].host[0] != '\0' && s_run[i].port == port && strcasecmp(s_run[i].host, host) == 0) {
			return &s_run[i];
		}
	}
	return NULL;
}

rdp_trust_kind rdp_trust_lookup(const char *host, u16 port, char *fp, size_t size)
{
	rdp_trust_kind kind = RDP_TRUST_NONE;
	const known_host *saved;
	const known_host *run;

	if (!s_ready) {
		return RDP_TRUST_NONE;
	}
	LightLock_Lock(&s_lock);
	saved = known_hosts_find(&s_saved, host, port);
	run = find_run(host, port);
	if (saved != NULL) {
		kind = RDP_TRUST_SAVED;
		snprintf(fp, size, "%s", saved->sha256);
	} else if (run != NULL) {
		kind = RDP_TRUST_RUN;
		snprintf(fp, size, "%s", run->sha256);
	}
	LightLock_Unlock(&s_lock);
	return kind;
}

bool rdp_trust_accept(const char *host, u16 port, const char *fp, bool save)
{
	known_host *run;
	bool ok = true;

	if (!s_ready) {
		return false;
	}
	LightLock_Lock(&s_lock);
	run = find_run(host, port);
	if (run == NULL) {
		run = &s_run[s_run_next];
		s_run_next = (s_run_next + 1) % RUN_MAX;
	}
	snprintf(run->host, sizeof(run->host), "%s", host);
	run->port = port;
	snprintf(run->sha256, sizeof(run->sha256), "%s", fp);

	if (save) {
		/* The list in memory changes only once the file has. */
		s_next = s_saved;
		ok = known_hosts_set(&s_next, host, port, fp) && known_hosts_save(&s_next, KNOWN_HOSTS_PATH);
		if (ok) {
			s_saved = s_next;
		}
	}
	LightLock_Unlock(&s_lock);
	return ok;
}

bool rdp_trust_forget(const char *host, u16 port)
{
	known_host *run;
	bool found = false;

	if (!s_ready) {
		return false;
	}
	LightLock_Lock(&s_lock);
	run = find_run(host, port);
	if (run != NULL) {
		memset(run, 0, sizeof(*run));
		found = true;
	}
	s_next = s_saved;
	if (known_hosts_remove(&s_next, host, port)) {
		found = true;
		if (known_hosts_save(&s_next, KNOWN_HOSTS_PATH)) {
			s_saved = s_next;
		} else {
			diag_logf("known hosts: could not save %s", KNOWN_HOSTS_PATH);
			found = false;
		}
	}
	LightLock_Unlock(&s_lock);
	return found;
}
