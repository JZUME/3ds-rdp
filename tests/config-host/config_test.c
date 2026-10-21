/*
 * Host test of the T13 connection profiles, the saved certificate
 * decisions and the certificate checks: the real config_file.c,
 * profiles.c, known_hosts.c, rdp_trust.c and rdp_cert.c, built for Linux
 * with ASan and UBSan and the system's OpenSSL.
 *
 * The certificates are made here: a CA and a server certificate it signed,
 * self-signed ones inside, after and before their dates, and a second key
 * for the same name (a changed certificate). Files go in FILES_DIR.
 */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include "config/config_file.h"
#include "config/known_hosts.h"
#include "config/profiles.h"
#include "config/settings.h"
#include "rdp/trust.h"
#include "rdp_cert.h"

#define FILES_DIR "config-host-files"
#define PROFILES_FILE FILES_DIR "/profiles.cfg"
#define SETTINGS_FILE FILES_DIR "/settings.cfg"
#define CA_FILE FILES_DIR "/ca-certs.pem"
#define DAY (24 * 60 * 60L)

static int s_failures;
static int s_checks;
static int s_lock_depth;

#define CHECK(cond)                                                                    \
	do {                                                                               \
		s_checks++;                                                                    \
		if (!(cond)) {                                                                 \
			s_failures++;                                                              \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
		}                                                                              \
	} while (0)

/* --- Stand-ins ------------------------------------------------------------ */

void LightLock_Lock(LightLock *lock)
{
	(void)lock;
	s_lock_depth++;
}

void LightLock_Unlock(LightLock *lock)
{
	(void)lock;
	s_lock_depth--;
}

void diag_logf(const char *fmt, ...)
{
	va_list args;

	va_start(args, fmt);
	printf("  log: ");
	vprintf(fmt, args);
	printf("\n");
	va_end(args);
}

/* --- Files ---------------------------------------------------------------- */

static void write_file(const char *path, const char *text)
{
	FILE *file = fopen(path, "w");

	if (file == NULL) {
		perror(path);
		exit(2);
	}
	fputs(text, file);
	fclose(file);
}

/* The whole file, or "" if it is missing. Static: one at a time. */
static const char *read_file(const char *path)
{
	static char text[16384];
	FILE *file = fopen(path, "r");
	size_t n = 0;

	text[0] = '\0';
	if (file != NULL) {
		n = fread(text, 1, sizeof(text) - 1, file);
		fclose(file);
	}
	text[n] = '\0';
	return text;
}

static bool exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0;
}

/* --- Profiles ------------------------------------------------------------- */

static void test_profiles(void)
{
	profile_list list;
	profile p;
	size_t skipped = 99;
	const char *saved;

	printf("profiles\n");

	/* A missing file is an empty list. */
	remove(PROFILES_FILE);
	CHECK(!profile_list_load(&list, PROFILES_FILE, &skipped));
	CHECK(list.count == 0 && skipped == 0);

	/* What a hand-edited file may hold: a password, bad values, an unknown key, a long line. */
	{
		char text[2048];
		char long_user[400];

		memset(long_user, 'x', sizeof(long_user) - 1);
		long_user[sizeof(long_user) - 1] = '\0';
		snprintf(text, sizeof(text),
			"# comment\n"
			"selected=1\n"
			"\n[profile]\nhost=192.168.1.15\nport=3389\nuser=DESKTOP\\casey\nsize=800x480\npassword=Hunter2Secret\n"
			"[profile]\nhost = pc.example.org \nport=3390\nuser=casey@example.org\nsize=1200x720\n"
			"[profile]\nhost=bad host\nport=3389\n"
			"[profile]\nhost=ok-host\nport=99999\ncolour=blue\nuser=%s\n"
			"[profile]\nport=3389\n",
			long_user);
		write_file(PROFILES_FILE, text);
	}
	CHECK(profile_list_load(&list, PROFILES_FILE, &skipped));
	CHECK(list.count == 3);
	CHECK(list.selected == 1);
	CHECK(strcmp(list.items[0].host, "192.168.1.15") == 0 && list.items[0].port == 3389);
	CHECK(strcmp(list.items[0].user, "DESKTOP\\casey") == 0);
	CHECK(list.items[0].width == 800 && list.items[0].height == 480);
	CHECK(strcmp(list.items[1].host, "pc.example.org") == 0 && list.items[1].port == 3390);
	CHECK(strcmp(profile_size_name(&list.items[1]), "1200x720") == 0);
	/* ok-host keeps its section but loses the bad port, the unknown key and the long user. */
	CHECK(strcmp(list.items[2].host, "ok-host") == 0 && list.items[2].port == 3389 && list.items[2].user[0] == '\0');
	/* No size: the default desktop size from the Settings tab. */
	CHECK(list.items[2].width == 0 && list.items[2].height == 0);
	/* password, "bad host" (and its section), 99999, colour, the long line, the section with no host. */
	CHECK(skipped == 7);

	/* Saved again: no password, in any form. */
	CHECK(profile_list_save(&list, PROFILES_FILE));
	saved = read_file(PROFILES_FILE);
	CHECK(strstr(saved, "Hunter2Secret") == NULL);
	CHECK(strstr(saved, "password=") == NULL);
	CHECK(strstr(saved, "user=DESKTOP\\casey\n") != NULL);
	CHECK(strstr(saved, "host=ok-host\nport=3389\nuser=\nsize=default\n") != NULL);
	CHECK(!exists(PROFILES_FILE ".tmp"));

	/* Round trip. */
	{
		profile_list again;

		CHECK(profile_list_load(&again, PROFILES_FILE, &skipped));
		CHECK(skipped == 0 && again.count == list.count && again.selected == list.selected);
		CHECK(memcmp(again.items, list.items, sizeof(again.items)) == 0);
	}

	/* Adding, up to six; removing keeps a sensible selection. */
	profile_defaults(&p);
	CHECK(!profile_list_add(&list, &p)); /* no host */
	snprintf(p.host, sizeof(p.host), "host4");
	CHECK(profile_list_add(&list, &p) && list.selected == 3);
	snprintf(p.host, sizeof(p.host), "host5");
	CHECK(profile_list_add(&list, &p));
	snprintf(p.host, sizeof(p.host), "host6");
	CHECK(profile_list_add(&list, &p) && list.count == PROFILE_MAX);
	snprintf(p.host, sizeof(p.host), "host7");
	CHECK(!profile_list_add(&list, &p));
	list.selected = 5;
	profile_list_remove(&list, 5);
	CHECK(list.count == 5 && list.selected == 4);
	list.selected = 3;
	profile_list_remove(&list, 0);
	CHECK(list.selected == 2 && strcmp(list.items[list.selected].host, "host4") == 0);
	profile_list_remove(&list, 9);
	CHECK(list.count == 4);
	while (list.count > 0) {
		profile_list_remove(&list, 0);
	}
	CHECK(list.selected == 0);

	/* Sizes cycle both ways, through the default after the largest. */
	profile_defaults(&p);
	CHECK(p.width == 0 && p.height == 0 && strcmp(profile_size_name(&p), "default") == 0);
	profile_cycle_size(&p, -1);
	CHECK(p.width == 1200 && p.height == 720);
	profile_cycle_size(&p, 1);
	CHECK(p.width == 0 && p.height == 0);
	profile_cycle_size(&p, 1);
	CHECK(p.width == 400 && p.height == 240);
	profile_cycle_size(&p, -1);
	CHECK(p.width == 0 && p.height == 0);
	{
		u16 w = 0;
		u16 h = 0;

		/* Without the default (the Settings tab's size), 0 x 0 goes to the first size. */
		profile_size_step(&w, &h, 1, false);
		CHECK(w == 400 && h == 240);
		profile_size_step(&w, &h, -1, false);
		CHECK(w == 1200 && h == 720);
		CHECK(!profile_size_parse("default", false, &w, &h));
		CHECK(profile_size_parse("default", true, &w, &h) && w == 0 && h == 0);
		CHECK(!profile_size_parse("640x480", true, &w, &h));
	}

	/* Validation. */
	CHECK(config_host_valid("DESKTOP-79P3JDR", PROFILE_HOST_MAX));
	CHECK(!config_host_valid("", PROFILE_HOST_MAX));
	CHECK(!config_host_valid("a/b", PROFILE_HOST_MAX));
	CHECK(!config_host_valid("|cmd", PROFILE_HOST_MAX));
	CHECK(!config_host_valid("host\n", PROFILE_HOST_MAX));
	CHECK(profile_user_valid("Jos\xc3\xa9 Garc\xc3\xad" "a"));
	CHECK(!profile_user_valid("a\nb"));
}

/* --- Settings --------------------------------------------------------------- */

static void test_settings(void)
{
	app_settings s;
	app_settings again;
	size_t skipped = 99;

	printf("settings\n");

	/* A missing file is the defaults: 268 MHz, 400 x 240, no logging, the clipboard on. */
	remove(SETTINGS_FILE);
	memset(&s, 0xff, sizeof(s));
	CHECK(!settings_load(&s, SETTINGS_FILE, &skipped));
	CHECK(skipped == 0);
	CHECK(!s.fast_cpu && !s.logging && s.clipboard && s.width == 400 && s.height == 240);

	/* A file from before T15 has no clipboard line: it stays on. */
	write_file(SETTINGS_FILE, "# 3DS RDP settings.\ncpu=268\nsize=400x240\nlogging=off\n");
	CHECK(settings_load(&s, SETTINGS_FILE, &skipped) && skipped == 0);
	CHECK(s.clipboard);

	/* Hand-edited: bad values keep their defaults, the default size is not a default here. */
	write_file(SETTINGS_FILE, "# comment\ncpu = 804\nlogging=sometimes\nsize=default\nlogging=on\ncolour=blue\nnonsense\n"
				  "clipboard=maybe\nclipboard = off\n");
	CHECK(settings_load(&s, SETTINGS_FILE, &skipped));
	CHECK(s.fast_cpu && s.logging && !s.clipboard && s.width == 400 && s.height == 240);
	CHECK(skipped == 5);

	/* Round trip. */
	s.width = 1000;
	s.height = 600;
	CHECK(settings_save(&s, SETTINGS_FILE));
	CHECK(strcmp(read_file(SETTINGS_FILE), "# 3DS RDP settings.\ncpu=804\nsize=1000x600\nlogging=on\nclipboard=off\n") == 0);
	CHECK(settings_load(&again, SETTINGS_FILE, &skipped) && skipped == 0);
	CHECK(memcmp(&again, &s, sizeof(s)) == 0);
	CHECK(!exists(SETTINGS_FILE ".tmp"));
}

/* --- Atomic writes ---------------------------------------------------------- */

static void test_atomic(void)
{
	const char *path = FILES_DIR "/atomic";
	FILE *file;
	char line[32];

	printf("atomic writes\n");
	remove(path);
	CHECK(config_write_atomic(path, "one\n", 4));
	CHECK(strcmp(read_file(path), "one\n") == 0);
	CHECK(config_write_atomic(path, "two\n", 4));
	CHECK(strcmp(read_file(path), "two\n") == 0);
	CHECK(!exists(FILES_DIR "/atomic.tmp"));

	/* A save stopped after removing the old file: the new one is read from path.tmp. */
	remove(path);
	write_file(FILES_DIR "/atomic.tmp", "three\n");
	file = config_open_read(path);
	CHECK(file != NULL);
	if (file != NULL) {
		CHECK(fgets(line, sizeof(line), file) != NULL && strcmp(line, "three\n") == 0);
		fclose(file);
	}
	remove(FILES_DIR "/atomic.tmp");

	/* A directory that is not there: false, nothing written. */
	CHECK(!config_write_atomic(FILES_DIR "/missing/file", "x", 1));
}

/* --- Known hosts ------------------------------------------------------------ */

static const char *const FP_A =
	"65:b8:9a:8f:00:11:22:33:44:55:66:77:88:99:aa:bb:cc:dd:ee:ff:00:11:22:33:44:55:66:77:88:99:4d:07";
static const char *const FP_B =
	"01:02:03:04:05:06:07:08:09:0a:0b:0c:0d:0e:0f:10:11:12:13:14:15:16:17:18:19:1a:1b:1c:1d:1e:1f:20";

static void test_known_hosts(void)
{
	known_hosts hosts;
	size_t skipped = 99;
	char upper[KNOWN_FINGERPRINT_MAX];

	printf("known hosts\n");
	remove(KNOWN_HOSTS_PATH);
	CHECK(known_hosts_load(&hosts, KNOWN_HOSTS_PATH, &skipped) && hosts.count == 0 && skipped == 0);

	CHECK(known_fingerprint_valid(FP_A));
	CHECK(!known_fingerprint_valid("65:b8"));
	CHECK(!known_fingerprint_valid(
		"65-b8-9a-8f-00-11-22-33-44-55-66-77-88-99-aa-bb-cc-dd-ee-ff-00-11-22-33-44-55-66-77-88-99-4d-07"));
	snprintf(upper, sizeof(upper), "%s", FP_A);
	for (char *c = upper; *c; c++) {
		if (*c >= 'a' && *c <= 'f') {
			*c = (char)(*c - 'a' + 'A');
		}
	}
	CHECK(known_fingerprint_equal(upper, FP_A));

	CHECK(known_hosts_set(&hosts, "MyPC", 3389, upper));
	CHECK(known_hosts_find(&hosts, "mypc", 3389) != NULL);
	CHECK(strcmp(known_hosts_find(&hosts, "mypc", 3389)->sha256, FP_A) == 0); /* stored in lower case */
	CHECK(known_hosts_find(&hosts, "mypc", 3390) == NULL);
	CHECK(known_hosts_set(&hosts, "mypc", 3389, FP_B) && hosts.count == 1); /* replaced */
	CHECK(!known_hosts_set(&hosts, "bad host", 3389, FP_A));
	CHECK(!known_hosts_set(&hosts, "pc2", 3389, "nope"));
	CHECK(known_hosts_set(&hosts, "10.0.0.2", 3389, FP_A));
	CHECK(known_hosts_save(&hosts, KNOWN_HOSTS_PATH));

	/* Read back, with lines a hand edit could add. */
	{
		FILE *file = fopen(KNOWN_HOSTS_PATH, "a");

		fprintf(file, "10.0.0.2 3389 sha256 %s\n", FP_B); /* a second line for one host: the first wins */
		fprintf(file, "pc3 3389 sha1 %s\n", FP_B);
		fprintf(file, "pc4 3389 sha256 %s extra\n", FP_B);
		fprintf(file, "pc5 0 sha256 %s\n", FP_B);
		fclose(file);
	}
	CHECK(known_hosts_load(&hosts, KNOWN_HOSTS_PATH, &skipped));
	CHECK(hosts.count == 2 && skipped == 4);
	CHECK(strcmp(known_hosts_find(&hosts, "10.0.0.2", 3389)->sha256, FP_A) == 0);

	CHECK(known_hosts_remove(&hosts, "MYPC", 3389) && hosts.count == 1);
	CHECK(!known_hosts_remove(&hosts, "mypc", 3389));

	/* Full. */
	for (int i = 0; hosts.count < KNOWN_HOSTS_MAX; i++) {
		char name[16];

		snprintf(name, sizeof(name), "h%d", i);
		CHECK(known_hosts_set(&hosts, name, 3389, FP_A));
	}
	CHECK(!known_hosts_set(&hosts, "one-more", 3389, FP_A));
	CHECK(known_hosts_save(&hosts, KNOWN_HOSTS_PATH));
	CHECK(known_hosts_load(&hosts, KNOWN_HOSTS_PATH, &skipped) && hosts.count == KNOWN_HOSTS_MAX && skipped == 0);
	remove(KNOWN_HOSTS_PATH);
}

/* --- Certificates ------------------------------------------------------------ */

typedef struct {
	EVP_PKEY *key;
	X509 *cert;
} made_cert;

static void add_ext(X509 *cert, X509 *issuer, int nid, const char *value)
{
	X509V3_CTX ctx;
	X509_EXTENSION *ext;

	X509V3_set_ctx(&ctx, issuer, cert, NULL, NULL, 0);
	ext = X509V3_EXT_conf_nid(NULL, &ctx, nid, value);
	if (ext == NULL || !X509_add_ext(cert, ext, -1)) {
		fprintf(stderr, "extension %d not added\n", nid);
		exit(2);
	}
	X509_EXTENSION_free(ext);
}

/*
 * A certificate for cn, valid from now + from_days to now + to_days, signed
 * by issuer (NULL: by its own key). key: reuse a key (NULL: a new one).
 */
static made_cert make_cert(const char *cn, long from_days, long to_days, const made_cert *issuer, bool ca, EVP_PKEY *key)
{
	static long serial = 1;
	made_cert out;
	X509_NAME *name;

	out.key = key != NULL ? key : EVP_EC_gen("P-256");
	if (key != NULL) {
		EVP_PKEY_up_ref(key);
	}
	out.cert = X509_new();
	if (out.key == NULL || out.cert == NULL) {
		fprintf(stderr, "certificate not made\n");
		exit(2);
	}
	X509_set_version(out.cert, 2);
	ASN1_INTEGER_set(X509_get_serialNumber(out.cert), serial++);
	X509_time_adj_ex(X509_getm_notBefore(out.cert), (int)from_days, 0, NULL);
	X509_time_adj_ex(X509_getm_notAfter(out.cert), (int)to_days, 0, NULL);
	X509_set_pubkey(out.cert, out.key);
	name = X509_get_subject_name(out.cert);
	X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, (const unsigned char *)cn, -1, -1, 0);
	X509_set_issuer_name(out.cert, issuer != NULL ? X509_get_subject_name(issuer->cert) : name);
	if (ca) {
		add_ext(out.cert, out.cert, NID_basic_constraints, "critical,CA:TRUE");
		add_ext(out.cert, out.cert, NID_key_usage, "critical,keyCertSign,cRLSign");
	} else {
		add_ext(out.cert, out.cert, NID_ext_key_usage, "serverAuth");
	}
	if (!X509_sign(out.cert, issuer != NULL ? issuer->key : out.key, EVP_sha256())) {
		fprintf(stderr, "certificate not signed\n");
		exit(2);
	}
	return out;
}

static void free_cert(made_cert *c)
{
	X509_free(c->cert);
	EVP_PKEY_free(c->key);
}

/* PEM of the certificates in order, as FreeRDP hands them over. Static: one at a time. */
static const char *pem_of(X509 *first, X509 *second, size_t *length)
{
	static char text[8192];
	BIO *bio = BIO_new(BIO_s_mem());
	int n;

	PEM_write_bio_X509(bio, first);
	if (second != NULL) {
		PEM_write_bio_X509(bio, second);
	}
	n = BIO_read(bio, text, sizeof(text) - 1);
	text[n > 0 ? n : 0] = '\0';
	BIO_free(bio);
	*length = (size_t)(n > 0 ? n : 0);
	return text;
}

static void expected_fingerprint(X509 *cert, char *out, size_t size)
{
	unsigned char md[EVP_MAX_MD_SIZE];
	unsigned int n = 0;
	size_t used = 0;

	X509_digest(cert, EVP_sha256(), md, &n);
	for (unsigned int i = 0; i < n; i++) {
		used += (size_t)snprintf(out + used, size - used, "%s%02x", i ? ":" : "", md[i]);
	}
}

static u32 inspect(X509 *cert, X509 *chain, const char *ca_file, rdp_cert_facts *facts)
{
	size_t length;
	const char *pem = pem_of(cert, chain, &length);

	if (!rdp_cert_inspect(pem, length, ca_file, facts)) {
		return 0xffffffff;
	}
	printf("  %-12s problems 0x%02x  %s to %s  %s\n", facts->common_name, (unsigned)facts->problems,
		facts->not_before, facts->not_after, facts->error);
	return facts->problems;
}

/*
 * What rdp_client.c's VerifyX509Certificate callback decides for a
 * certificate FreeRDP did not verify, given the name check's result.
 */
static rdp_trust_action decide(const char *host, const rdp_cert_facts *facts, bool mismatch, bool *can_save)
{
	char known[KNOWN_FINGERPRINT_MAX] = "";
	rdp_trust_kind kind = rdp_trust_lookup(host, 3389, known, sizeof(known));

	return rdp_trust_decide(kind, known, facts->sha256, facts->problems | (mismatch ? RDP_CERT_NAME_MISMATCH : 0),
		can_save);
}

static void test_certificates(void)
{
	made_cert ca = make_cert("Test CA", -10, 3650, NULL, true, NULL);
	made_cert leaf = make_cert("pc.example.org", -1, 365, &ca, false, NULL);
	made_cert leaf_expired = make_cert("old.example.org", -400, -35, &ca, false, NULL);
	made_cert self = make_cert("DESKTOP-79P3JDR", -1, 180, NULL, false, NULL);
	made_cert self_expired = make_cert("DESKTOP-79P3JDR", -200, -20, NULL, false, NULL);
	made_cert self_future = make_cert("DESKTOP-79P3JDR", 30, 210, NULL, false, NULL);
	made_cert self_renewed = make_cert("DESKTOP-79P3JDR", 0, 180, NULL, false, NULL);
	rdp_cert_facts facts;
	char fp[KNOWN_FINGERPRINT_MAX];
	char text[80];
	bool can_save;

	printf("certificates\n");
	{
		BIO *bio = BIO_new_file(CA_FILE, "w");

		PEM_write_bio_X509(bio, ca.cert);
		BIO_free(bio);
	}

	/* Trusted: chains to the CA file. FreeRDP accepts it when the name matches, and never asks. */
	CHECK(inspect(leaf.cert, NULL, CA_FILE, &facts) == 0);
	expected_fingerprint(leaf.cert, fp, sizeof(fp));
	CHECK(strcmp(facts.sha256, fp) == 0);
	CHECK(known_fingerprint_valid(facts.sha256));
	CHECK(strcmp(facts.common_name, "pc.example.org") == 0);
	CHECK(strcmp(facts.subject, "CN=pc.example.org") == 0);
	CHECK(strcmp(facts.issuer, "CN=Test CA") == 0);
	CHECK(strlen(facts.not_after) == strlen("2026-04-01 12:00 UTC"));
	/* The same certificate by IP: FreeRDP flags the name. Saving is allowed. */
	CHECK(decide("192.0.2.1", &facts, true, &can_save) == RDP_TRUST_ASK && can_save);

	/* The CA unknown: with or without the CA in the chain sent. */
	CHECK(inspect(leaf.cert, NULL, NULL, &facts) == RDP_CERT_UNKNOWN_ISSUER);
	CHECK(inspect(leaf.cert, ca.cert, NULL, &facts) == RDP_CERT_UNKNOWN_ISSUER);
	CHECK(inspect(leaf.cert, NULL, FILES_DIR "/no-such-file.pem", &facts) == RDP_CERT_UNKNOWN_ISSUER);

	/* Expired, from a trusted CA. */
	CHECK(inspect(leaf_expired.cert, NULL, CA_FILE, &facts) == RDP_CERT_EXPIRED);
	CHECK(decide("old.example.org", &facts, false, &can_save) == RDP_TRUST_ASK && !can_save);

	/* Self-signed, as Windows makes them; and outside its dates. */
	CHECK(inspect(self.cert, NULL, CA_FILE, &facts) == RDP_CERT_SELF_SIGNED);
	CHECK(decide("desktop-79p3jdr", &facts, false, &can_save) == RDP_TRUST_ASK && can_save);
	CHECK(inspect(self_expired.cert, NULL, NULL, &facts) == (RDP_CERT_SELF_SIGNED | RDP_CERT_EXPIRED));
	CHECK(decide("192.0.2.9", &facts, true, &can_save) == RDP_TRUST_ASK && !can_save);
	CHECK(inspect(self_future.cert, NULL, NULL, &facts) == (RDP_CERT_SELF_SIGNED | RDP_CERT_NOT_YET_VALID));
	CHECK(decide("192.0.2.9", &facts, true, &can_save) == RDP_TRUST_ASK && !can_save);
	CHECK(strcmp(rdp_cert_problems_text(facts.problems | RDP_CERT_NAME_MISMATCH, text, sizeof(text)),
		      "NOT YET VALID, self-signed, name mismatch") == 0);
	CHECK(strcmp(rdp_cert_problems_text(0, text, sizeof(text)), "none") == 0);

	/* Not a certificate. */
	CHECK(!rdp_cert_inspect("-----BEGIN CERTIFICATE-----\nnope\n-----END CERTIFICATE-----\n", 58, NULL, &facts));
	CHECK(!rdp_cert_inspect("", 0, NULL, &facts));
	CHECK(!rdp_cert_inspect(NULL, 10, NULL, &facts));

	/* --- Remembered decisions, as the prompt makes them --- */
	printf("trust decisions\n");
	remove(KNOWN_HOSTS_PATH);
	rdp_trust_init();
	CHECK(inspect(self.cert, NULL, NULL, &facts) == RDP_CERT_SELF_SIGNED);

	/* Accept until exit: known for this run only, nothing written. */
	CHECK(rdp_trust_accept("192.0.2.10", 3389, facts.sha256, false));
	CHECK(!exists(KNOWN_HOSTS_PATH));
	CHECK(rdp_trust_lookup("192.0.2.10", 3389, fp, sizeof(fp)) == RDP_TRUST_RUN);
	CHECK(decide("192.0.2.10", &facts, true, &can_save) == RDP_TRUST_ACCEPT);

	/* Accept and save: in the file, and found again when the file is read again. */
	CHECK(rdp_trust_accept("192.0.2.11", 3389, facts.sha256, true));
	CHECK(strstr(read_file(KNOWN_HOSTS_PATH), facts.sha256) != NULL);
	rdp_trust_init();
	CHECK(rdp_trust_lookup("192.0.2.11", 3389, fp, sizeof(fp)) == RDP_TRUST_SAVED);
	CHECK(decide("192.0.2.11", &facts, true, &can_save) == RDP_TRUST_ACCEPT);
	/* Reading the file again keeps what was accepted for this run. */
	CHECK(rdp_trust_lookup("192.0.2.10", 3389, fp, sizeof(fp)) == RDP_TRUST_RUN);
	CHECK(strstr(read_file(KNOWN_HOSTS_PATH), "192.0.2.10") == NULL);

	/* A different key for the same host: changed, rejected without a prompt, and not savable. */
	CHECK(inspect(self_renewed.cert, NULL, NULL, &facts) == RDP_CERT_SELF_SIGNED);
	CHECK(decide("192.0.2.11", &facts, true, &can_save) == RDP_TRUST_REJECT_CHANGED && !can_save);
	/* Also against one accepted only for this run. */
	CHECK(rdp_trust_accept("192.0.2.12", 3389, fp, false));
	CHECK(decide("192.0.2.12", &facts, true, &can_save) == RDP_TRUST_REJECT_CHANGED);
	/* Another port of the same host is another server. */
	{
		char other[KNOWN_FINGERPRINT_MAX];

		CHECK(rdp_trust_lookup("192.0.2.11", 3390, other, sizeof(other)) == RDP_TRUST_NONE);
	}

	/* The same certificate, now outside its dates: asked again, cannot be saved. */
	CHECK(rdp_trust_decide(RDP_TRUST_SAVED, fp, fp, RDP_CERT_SELF_SIGNED | RDP_CERT_EXPIRED, &can_save) ==
		RDP_TRUST_ASK);
	CHECK(!can_save);

	/* Forget the old one: the renewed certificate is asked about, and can be saved. */
	CHECK(rdp_trust_forget("192.0.2.11", 3389));
	CHECK(!rdp_trust_forget("192.0.2.11", 3389));
	CHECK(strstr(read_file(KNOWN_HOSTS_PATH), "192.0.2.11") == NULL);
	CHECK(decide("192.0.2.11", &facts, true, &can_save) == RDP_TRUST_ASK && can_save);
	CHECK(rdp_trust_accept("192.0.2.11", 3389, facts.sha256, true));
	CHECK(decide("192.0.2.11", &facts, true, &can_save) == RDP_TRUST_ACCEPT);

	CHECK(s_lock_depth == 0);

	/* The file holds fingerprints only: no private key, no certificate, no user. */
	{
		const char *saved = read_file(KNOWN_HOSTS_PATH);

		CHECK(strstr(saved, "BEGIN") == NULL);
		CHECK(strstr(saved, "DESKTOP") == NULL);
	}

	free_cert(&ca);
	free_cert(&leaf);
	free_cert(&leaf_expired);
	free_cert(&self);
	free_cert(&self_expired);
	free_cert(&self_future);
	free_cert(&self_renewed);
}

int main(void)
{
	if (mkdir(FILES_DIR, 0755) != 0 && errno != EEXIST) {
		perror(FILES_DIR);
		return 2;
	}

	test_profiles();
	test_settings();
	test_atomic();
	test_known_hosts();
	test_certificates();

	printf("%d checks, %d failed\n", s_checks, s_failures);
	return s_failures == 0 ? 0 : 1;
}
