/*
 * Host test of the T13 connection profiles, the saved certificate
 * decisions, the certificate checks and the T19 saved passwords: the real
 * config_file.c, profiles.c, known_hosts.c, credentials.c, rdp_trust.c,
 * rdp_cert.c and rdp_passwords.c, built for Linux with ASan and UBSan and
 * the system's OpenSSL.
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

#include <dirent.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include "config/config_file.h"
#include "config/credentials.h"
#include "config/known_hosts.h"
#include "config/profiles.h"
#include "config/settings.h"
#include "platform/platform.h"
#include "rdp/passwords.h"
#include "rdp/trust.h"
#include "rdp_cert.h"

#define FILES_DIR "config-host-files"
#define PROFILES_FILE FILES_DIR "/profiles.cfg"
#define SETTINGS_FILE FILES_DIR "/settings.cfg"
#define CA_FILE FILES_DIR "/ca-certs.pem"
#define CRED_FILE FILES_DIR "/credentials.bin"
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

/* Everything logged, so the test can look for passwords in it. */
static char s_log[65536];
static size_t s_log_used;

void diag_logf(const char *fmt, ...)
{
	va_list args;
	int n;

	va_start(args, fmt);
	printf("  log: ");
	vprintf(fmt, args);
	printf("\n");
	va_end(args);

	va_start(args, fmt);
	n = vsnprintf(s_log + s_log_used, sizeof(s_log) - s_log_used, fmt, args);
	va_end(args);
	if (n > 0 && (size_t)n < sizeof(s_log) - s_log_used - 1) {
		s_log_used += (size_t)n;
		s_log[s_log_used++] = '\n';
		s_log[s_log_used] = '\0';
	}
}

/* This console's secret: another console's when s_other_console, none when s_no_secret. */
static bool s_other_console;
static bool s_no_secret;

bool platform_console_secret(u8 out[PLATFORM_SECRET_SIZE])
{
	static const u8 mine[PLATFORM_SECRET_SIZE] = { 0x5e, 0x11, 0xa7, 0x09, 0x3c, 0xd2, 0x81, 0x6f };
	static const u8 other[PLATFORM_SECRET_SIZE] = { 0x5e, 0x11, 0xa7, 0x09, 0x3c, 0xd2, 0x81, 0x70 };

	if (s_no_secret) {
		return false;
	}
	memcpy(out, s_other_console ? other : mine, PLATFORM_SECRET_SIZE);
	return true;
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

/* A binary file into out; its size, or 0 if it is missing. */
static size_t read_bytes(const char *path, u8 *out, size_t size)
{
	FILE *file = fopen(path, "rb");
	size_t n = 0;

	if (file != NULL) {
		n = fread(out, 1, size, file);
		fclose(file);
	}
	return n;
}

static void write_bytes(const char *path, const u8 *data, size_t size)
{
	FILE *file = fopen(path, "wb");

	if (file == NULL) {
		perror(path);
		exit(2);
	}
	fwrite(data, 1, size, file);
	fclose(file);
}

static bool contains(const u8 *data, size_t size, const char *text)
{
	size_t len = strlen(text);

	for (size_t i = 0; len > 0 && i + len <= size; i++) {
		if (memcmp(data + i, text, len) == 0) {
			return true;
		}
	}
	return false;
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

	/* A missing file is the defaults: 268 MHz, 400 x 240, no logging. */
	remove(SETTINGS_FILE);
	memset(&s, 0xff, sizeof(s));
	CHECK(!settings_load(&s, SETTINGS_FILE, &skipped));
	CHECK(skipped == 0);
	CHECK(!s.fast_cpu && !s.logging && !s.passwords && s.width == 400 && s.height == 240);
	CHECK(s.timeout_ms == SETTINGS_TIMEOUT_DEFAULT_MS);

	/* Hand-edited: bad values keep their defaults, the default size is not a default here. */
	write_file(SETTINGS_FILE, "# comment\ncpu = 804\nlogging=sometimes\nsize=default\nlogging=on\ncolour=blue\nnonsense\n");
	CHECK(settings_load(&s, SETTINGS_FILE, &skipped));
	CHECK(s.fast_cpu && s.logging && s.width == 400 && s.height == 240);
	CHECK(skipped == 4);

	/* Round trip. */
	s.width = 1000;
	s.height = 600;
	CHECK(settings_save(&s, SETTINGS_FILE));
	CHECK(strcmp(read_file(SETTINGS_FILE),
			  "# 3DS RDP settings.\ncpu=804\nsize=1000x600\nlogging=on\npasswords=off\ntimeout_ms=5000\n") == 0);
	CHECK(settings_load(&again, SETTINGS_FILE, &skipped) && skipped == 0);
	CHECK(memcmp(&again, &s, sizeof(s)) == 0);
	CHECK(!exists(SETTINGS_FILE ".tmp"));

	/* Saved passwords (T19): off unless the file says on. */
	write_file(SETTINGS_FILE, "passwords=on\n");
	CHECK(settings_load(&s, SETTINGS_FILE, &skipped) && skipped == 0 && s.passwords);
	CHECK(settings_save(&s, SETTINGS_FILE));
	CHECK(strstr(read_file(SETTINGS_FILE), "\npasswords=on\n") != NULL);
	write_file(SETTINGS_FILE, "passwords=yes\n");
	CHECK(settings_load(&s, SETTINGS_FILE, &skipped) && skipped == 1 && !s.passwords);

	/* The connect timeout: only whole milliseconds in range; anything else keeps 5 s. */
	write_file(SETTINGS_FILE, "timeout_ms=12000\n");
	CHECK(settings_load(&s, SETTINGS_FILE, &skipped) && skipped == 0 && s.timeout_ms == 12000);
	CHECK(settings_save(&s, SETTINGS_FILE));
	CHECK(strstr(read_file(SETTINGS_FILE), "\ntimeout_ms=12000\n") != NULL);
	write_file(SETTINGS_FILE, "timeout_ms=500\ntimeout_ms=30000\n");
	CHECK(settings_load(&s, SETTINGS_FILE, &skipped) && skipped == 0 && s.timeout_ms == 30000);
	write_file(SETTINGS_FILE, "timeout_ms=499\ntimeout_ms=30001\ntimeout_ms=5s\ntimeout_ms=-1\ntimeout_ms=\n");
	CHECK(settings_load(&s, SETTINGS_FILE, &skipped) && skipped == 5 && s.timeout_ms == SETTINGS_TIMEOUT_DEFAULT_MS);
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

/* --- Saved passwords (T19) ---------------------------------------------------- */

#define PW_A "correct horse battery staple"
#define PW_B "Tr0ub4dor&3"

static const u8 SECRET[PLATFORM_SECRET_SIZE] = { 0x5e, 0x11, 0xa7, 0x09, 0x3c, 0xd2, 0x81, 0x6f };
static const u8 SECRET_OTHER[PLATFORM_SECRET_SIZE] = { 0x5e, 0x11, 0xa7, 0x09, 0x3c, 0xd2, 0x81, 0x70 };

/*
 * Both entries of a two-entry file open, with the right passwords, and
 * nothing in the file was skipped (a changed entry count only adds or
 * loses entries, which the load reports).
 */
static bool both_open(const char *path)
{
	static cred_store store;
	cred_key key;
	char out[CRED_SECRET_MAX];
	size_t skipped = 0;
	bool ok;

	if (!cred_store_load(&store, path, &skipped) || skipped != 0 ||
		!cred_derive_key(&store, SECRET, sizeof(SECRET), &key)) {
		return false;
	}
	ok = cred_store_get(&store, &key, "192.168.1.15", 3389, "casey", out, sizeof(out)) == CRED_OK &&
		strcmp(out, PW_A) == 0;
	ok = ok && cred_store_get(&store, &key, "rdp.example", 3390, "CORP\\casey", out, sizeof(out)) == CRED_OK &&
		strcmp(out, PW_B) == 0;
	return ok;
}

static void test_credentials(void)
{
	static u8 file[8192];
	static u8 copy[8192];
	static cred_store store;
	static cred_store again;
	cred_key key;
	cred_key key2;
	cred_entry e1;
	cred_entry e2;
	char out[CRED_SECRET_MAX];
	char long_pw[CRED_SECRET_MAX + 1];
	size_t skipped = 99;
	size_t size;
	size_t size_short;
	bool all_refused;

	printf("saved passwords: store\n");
	remove(CRED_FILE);

	/* No file: empty, no salt; nothing can be sealed until it has one. */
	CHECK(!cred_store_load(&store, CRED_FILE, &skipped) && skipped == 0);
	CHECK(store.count == 0 && !store.salted);
	CHECK(!cred_derive_key(&store, SECRET, sizeof(SECRET), &key));
	CHECK(!cred_store_save(&store, CRED_FILE) && !exists(CRED_FILE));
	CHECK(cred_store_salt(&store) && store.salted);

	/* The key: the same for the same secret and salt, different for another console or salt. */
	CHECK(cred_derive_key(&store, SECRET, sizeof(SECRET), &key));
	CHECK(cred_derive_key(&store, SECRET, sizeof(SECRET), &key2) && memcmp(&key, &key2, sizeof(key)) == 0);
	CHECK(cred_derive_key(&store, SECRET_OTHER, sizeof(SECRET_OTHER), &key2) && memcmp(&key, &key2, sizeof(key)) != 0);
	cred_store_init(&again);
	CHECK(cred_store_salt(&again) && memcmp(again.salt, store.salt, CRED_SALT_SIZE) != 0);
	CHECK(cred_derive_key(&again, SECRET, sizeof(SECRET), &key2) && memcmp(&key, &key2, sizeof(key)) != 0);

	/* What can be sealed: a valid host and a user name, a password of 1 to 127 bytes. */
	memset(long_pw, 'x', CRED_SECRET_MAX - 1);
	long_pw[CRED_SECRET_MAX - 1] = '\0';
	CHECK(cred_seal(&store, &key, "host", 3389, "casey", long_pw, &e1));
	long_pw[CRED_SECRET_MAX - 1] = 'x';
	long_pw[CRED_SECRET_MAX] = '\0';
	CHECK(!cred_seal(&store, &key, "host", 3389, "casey", long_pw, &e1));
	CHECK(!cred_seal(&store, &key, "host", 3389, "casey", "", &e1));
	CHECK(!cred_seal(&store, &key, "host", 3389, "", PW_A, &e1));
	CHECK(!cred_seal(&store, &key, "bad host", 3389, "casey", PW_A, &e1));
	CHECK(!cred_seal(&store, &key, "host", 0, "casey", PW_A, &e1));
	CHECK(!cred_seal(&store, &key, "host", 3389, "line\nbreak", PW_A, &e1));

	/* A fresh nonce for every seal, so the same password never seals the same way twice. */
	CHECK(cred_seal(&store, &key, "host", 3389, "casey", PW_A, &e1));
	CHECK(cred_seal(&store, &key, "host", 3389, "casey", PW_A, &e2));
	CHECK(memcmp(e1.nonce, e2.nonce, CRED_NONCE_SIZE) != 0 && memcmp(e1.cipher, e2.cipher, CRED_SECRET_MAX) != 0);
	{
		static u8 nonces[500][CRED_NONCE_SIZE];
		bool unique = true;

		for (int i = 0; i < 500; i++) {
			CHECK(cred_seal(&store, &key, "host", 3389, "casey", PW_A, &e1));
			memcpy(nonces[i], e1.nonce, CRED_NONCE_SIZE);
			for (int j = 0; j < i && unique; j++) {
				unique = memcmp(nonces[i], nonces[j], CRED_NONCE_SIZE) != 0;
			}
		}
		CHECK(unique);
	}
	CHECK(cred_open(&store, &key, &e1, out, sizeof(out)) == CRED_OK && strcmp(out, PW_A) == 0);
	/* A buffer too small for any password is refused rather than cut. */
	CHECK(cred_open(&store, &key, &e1, out, 16) == CRED_BROKEN);

	/* Round trip through the file. */
	CHECK(cred_store_set(&store, &key, "192.168.1.15", 3389, "casey", PW_A));
	CHECK(cred_store_set(&store, &key, "rdp.example", 3390, "CORP\\casey", PW_B));
	CHECK(store.count == 2);
	CHECK(cred_store_save(&store, CRED_FILE));
	CHECK(!exists(CRED_FILE ".tmp"));
	CHECK(cred_store_load(&again, CRED_FILE, &skipped) && skipped == 0 && again.count == 2);
	CHECK(memcmp(again.salt, store.salt, CRED_SALT_SIZE) == 0);
	CHECK(both_open(CRED_FILE));
	CHECK(cred_store_get(&again, &key, "192.168.1.15", 3389, "nobody", out, sizeof(out)) == CRED_NONE && out[0] == '\0');

	/* No password in the file, and the same size whatever the passwords' lengths. */
	size = read_bytes(CRED_FILE, file, sizeof(file));
	CHECK(size > 0 && !contains(file, size, PW_A) && !contains(file, size, PW_B));
	CHECK(contains(file, size, "192.168.1.15") && contains(file, size, "CORP\\casey"));
	CHECK(cred_store_set(&store, &key, "192.168.1.15", 3389, "casey", "a"));
	CHECK(cred_store_save(&store, FILES_DIR "/short.bin"));
	size_short = read_bytes(FILES_DIR "/short.bin", copy, sizeof(copy));
	CHECK(size_short == size);
	/* Replaced, not added. */
	CHECK(store.count == 2);

	/* Another console's key, or none of the right ones: nothing opens, nothing is half-used. */
	CHECK(cred_derive_key(&again, SECRET_OTHER, sizeof(SECRET_OTHER), &key2));
	strcpy(out, "untouched");
	CHECK(cred_store_get(&again, &key2, "192.168.1.15", 3389, "casey", out, sizeof(out)) == CRED_BROKEN);
	CHECK(out[0] == '\0');
	CHECK(cred_store_verify(&again, &key2) == 2 && again.count == 0);

	/* Every single byte changed anywhere in the file: the two entries never both open. */
	all_refused = true;
	for (size_t i = 0; i < size; i++) {
		memcpy(copy, file, size);
		copy[i] ^= 0x01;
		write_bytes(FILES_DIR "/tampered.bin", copy, size);
		if (both_open(FILES_DIR "/tampered.bin")) {
			all_refused = false;
			fprintf(stderr, "  byte %lu changed and still opened\n", (unsigned long)i);
		}
	}
	CHECK(all_refused);
	/* Something added at the end is reported. */
	memcpy(copy, file, size);
	copy[size] = 0;
	write_bytes(FILES_DIR "/tampered.bin", copy, size + 1);
	CHECK(!both_open(FILES_DIR "/tampered.bin"));
	/* Cut short anywhere: never both. */
	for (size_t cut = 0; cut < size; cut += 7) {
		write_bytes(FILES_DIR "/tampered.bin", file, cut);
		CHECK(!both_open(FILES_DIR "/tampered.bin"));
	}

	/* An entry moved to another host, port or user name does not open. */
	CHECK(cred_store_load(&again, CRED_FILE, NULL));
	e1 = again.items[0];
	snprintf(e1.host, sizeof(e1.host), "192.168.1.16");
	CHECK(cred_open(&again, &key, &e1, out, sizeof(out)) == CRED_BROKEN);
	e1 = again.items[0];
	e1.port = 3390;
	CHECK(cred_open(&again, &key, &e1, out, sizeof(out)) == CRED_BROKEN);
	e1 = again.items[0];
	snprintf(e1.user, sizeof(e1.user), "admin");
	CHECK(cred_open(&again, &key, &e1, out, sizeof(out)) == CRED_BROKEN);
	/* The second entry's sealed password put under the first entry's host and user. */
	e1 = again.items[0];
	memcpy(e1.nonce, again.items[1].nonce, CRED_NONCE_SIZE);
	memcpy(e1.cipher, again.items[1].cipher, CRED_SECRET_MAX);
	memcpy(e1.tag, again.items[1].tag, CRED_TAG_SIZE);
	CHECK(cred_open(&again, &key, &e1, out, sizeof(out)) == CRED_BROKEN);
	/* And into another file (another salt). */
	CHECK(cred_derive_key(&store, SECRET, sizeof(SECRET), &key2));
	cred_store_init(&again);
	CHECK(cred_store_salt(&again));
	CHECK(cred_open(&again, &key2, &store.items[0], out, sizeof(out)) == CRED_BROKEN);

	/* A second entry for the same host, port and user is skipped; so are not-ours headers. */
	again = store;
	again.items[1] = again.items[0];
	CHECK(cred_store_save(&again, FILES_DIR "/dup.bin"));
	CHECK(cred_store_load(&again, FILES_DIR "/dup.bin", &skipped) && again.count == 1 && skipped == 1);
	write_file(FILES_DIR "/dup.bin", "3DSRDPPW but not really\n");
	CHECK(!cred_store_load(&again, FILES_DIR "/dup.bin", &skipped) && again.count == 0 && !again.salted);

	/* Removal, and a full store. */
	CHECK(cred_store_remove(&store, "rdp.example", 3390, "CORP\\casey") && store.count == 1);
	CHECK(!cred_store_remove(&store, "rdp.example", 3390, "CORP\\casey"));
	for (int i = 0; store.count < CRED_MAX; i++) {
		char host[16];

		snprintf(host, sizeof(host), "h%d", i);
		CHECK(cred_store_set(&store, &key, host, 3389, "casey", PW_A));
	}
	CHECK(!cred_store_set(&store, &key, "one-more", 3389, "casey", PW_A));
	CHECK(cred_store_save(&store, CRED_FILE));
	CHECK(cred_store_load(&again, CRED_FILE, &skipped) && again.count == CRED_MAX && skipped == 0);
	cred_store_clear(&store);
	CHECK(store.count == 0 && !store.salted);

	cred_wipe(&key, sizeof(key));
	cred_wipe(&key2, sizeof(key2));
	remove(FILES_DIR "/short.bin");
	remove(FILES_DIR "/tampered.bin");
	remove(FILES_DIR "/dup.bin");
	remove(CRED_FILE);
}

static profile make_profile(const char *host, u16 port, const char *user)
{
	profile p;

	profile_defaults(&p);
	snprintf(p.host, sizeof(p.host), "%s", host);
	p.port = port;
	snprintf(p.user, sizeof(p.user), "%s", user);
	return p;
}

/* Every file in FILES_DIR: none may hold a test password. */
static bool files_hold(const char *password)
{
	static u8 data[65536];
	DIR *dir = opendir(FILES_DIR);
	struct dirent *ent;
	bool found = false;

	if (dir == NULL) {
		return false;
	}
	while ((ent = readdir(dir)) != NULL) {
		char path[512];
		size_t size;

		if (ent->d_name[0] == '.') {
			continue;
		}
		snprintf(path, sizeof(path), "%s/%s", FILES_DIR, ent->d_name);
		size = read_bytes(path, data, sizeof(data));
		if (contains(data, size, password)) {
			fprintf(stderr, "  %s holds a password\n", path);
			found = true;
		}
	}
	closedir(dir);
	return found;
}

static void test_passwords(void)
{
	profile_list list;
	profile home = make_profile("192.168.1.15", 3389, "casey");
	profile work = make_profile("rdp.example", 3390, "CORP\\casey");
	profile anon = make_profile("192.168.1.15", 3389, "");
	char out[CRED_SECRET_MAX];
	static u8 file[8192];
	size_t size;

	printf("saved passwords: the app's rules\n");
	remove(CRED_FILE);
	memset(&list, 0, sizeof(list));
	CHECK(profile_list_add(&list, &home) && profile_list_add(&list, &work) && profile_list_add(&list, &anon));

	/* Off: nothing read, nothing written, as in T13. */
	passwords_init(false, &list);
	CHECK(!passwords_enabled());
	CHECK(!passwords_hold(&home, PW_A) && !passwords_holding());
	CHECK(!passwords_commit());
	CHECK(passwords_get(&home, out, sizeof(out)) == PASSWORD_NONE);
	CHECK(!exists(CRED_FILE));
	/* A file there while off is not read. */
	write_file(CRED_FILE, "not read\n");
	passwords_init(false, &list);
	CHECK(!passwords_saved(&home) && strcmp(read_file(CRED_FILE), "not read\n") == 0);
	remove(CRED_FILE);

	/* Without this console's secret it cannot be turned on. */
	s_no_secret = true;
	CHECK(!passwords_enable(true) && !passwords_enabled());
	s_no_secret = false;

	/* On. Held, then the connection failed: never saved. */
	CHECK(passwords_enable(true) && passwords_enabled());
	CHECK(passwords_hold(&home, "wrong one") && passwords_holding());
	passwords_release();
	CHECK(!passwords_holding() && !passwords_commit());
	CHECK(!exists(CRED_FILE) && !passwords_saved(&home));

	/* A profile without a user name has nothing to bind a password to. */
	CHECK(!passwords_hold(&anon, PW_A));

	/* Held, then connected: saved. */
	CHECK(passwords_hold(&home, PW_A) && passwords_commit());
	CHECK(passwords_hold(&work, PW_B) && passwords_commit());
	CHECK(exists(CRED_FILE) && passwords_saved(&home) && passwords_saved(&work) && !passwords_saved(&anon));
	CHECK(passwords_get(&home, out, sizeof(out)) == PASSWORD_FOUND && strcmp(out, PW_A) == 0);

	/* After a restart: still there. */
	passwords_init(true, &list);
	CHECK(passwords_saved(&home) && passwords_get(&work, out, sizeof(out)) == PASSWORD_FOUND && strcmp(out, PW_B) == 0);

	/* The same file on another console: nothing opens, so each is asked for. */
	s_other_console = true;
	passwords_init(true, &list);
	CHECK(passwords_enabled() && !passwords_saved(&home) && !passwords_saved(&work));
	CHECK(passwords_get(&home, out, sizeof(out)) == PASSWORD_NONE && out[0] == '\0');
	s_other_console = false;

	/* Changed by hand: that entry is dropped, the other still opens. */
	size = read_bytes(CRED_FILE, file, sizeof(file));
	CHECK(size > 100);
	file[size - 1] ^= 0x80;
	write_bytes(CRED_FILE, file, size);
	passwords_init(true, &list);
	CHECK(passwords_saved(&home) && !passwords_saved(&work));
	file[size - 1] ^= 0x80;
	write_bytes(CRED_FILE, file, size);

	/* A profile that is gone: its password is dropped. */
	profile_list_remove(&list, 1);
	passwords_init(true, &list);
	CHECK(passwords_saved(&home) && !passwords_saved(&work));

	/* Forget (the Hosts tab's Forget, Delete and edits of host, port or user). */
	CHECK(passwords_forget(&home) && !passwords_saved(&home));
	CHECK(!passwords_forget(&home));
	/* The last one gone: the file is gone. */
	CHECK(!exists(CRED_FILE));

	/* A held password for a profile forgotten before the connection is made is never saved. */
	CHECK(passwords_hold(&home, PW_A));
	passwords_forget(&home);
	CHECK(!passwords_commit() && !exists(CRED_FILE));

	/* Off again: the file goes, and nothing is there in memory. */
	CHECK(passwords_hold(&home, PW_A) && passwords_commit() && exists(CRED_FILE));
	CHECK(passwords_enable(false) && !passwords_enabled());
	CHECK(!exists(CRED_FILE) && !exists(CRED_FILE ".tmp"));
	CHECK(!passwords_saved(&home) && passwords_get(&home, out, sizeof(out)) == PASSWORD_NONE);
	/* Turned on again: none saved. */
	CHECK(passwords_enable(true) && !passwords_saved(&home));
	passwords_enable(false);

	/* No file the client wrote, and nothing it logged, holds a password. */
	CHECK(!files_hold(PW_A) && !files_hold(PW_B) && !files_hold("wrong one"));
	CHECK(strstr(s_log, PW_A) == NULL && strstr(s_log, PW_B) == NULL && strstr(s_log, "wrong one") == NULL);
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
	test_credentials();
	test_passwords();

	printf("%d checks, %d failed\n", s_checks, s_failures);
	return s_failures == 0 ? 0 : 1;
}
