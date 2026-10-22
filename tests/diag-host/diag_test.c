/*
 * Host test of the diagnostic log's bounds and cleanup (T21): the real
 * diag.c, built for Linux with ASan and UBSan and a small
 * DIAG_LOG_MAX_BYTES.
 *
 * A long run never takes diag.log and diag.log.1 past about twice the
 * limit, and turning file logging off, or starting with it off, leaves
 * none of the logs or snapshots on the "SD card" (./sdmc:/3ds/3ds-rdp).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "diag/diag.h"
#include "platform/platform.h"

static int s_failures;
static int s_checks;
static int s_lock_depth;
/* Lines come from "another thread", so they queue instead of printing. */
static bool s_quiet;

#define CHECK(cond)                                                                    \
	do {                                                                               \
		s_checks++;                                                                    \
		if (!(cond)) {                                                                 \
			s_failures++;                                                              \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
		}                                                                              \
	} while (0)

/* --- Stand-ins ------------------------------------------------------------ */

u32 __ctru_heap_size = 64 * 1024 * 1024;

void LightLock_Init(LightLock *lock)
{
	*lock = 0;
}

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

Thread threadGetCurrent(void)
{
	return s_quiet ? (Thread)1 : NULL;
}

u64 svcGetSystemTick(void)
{
	static u64 tick;

	return tick += SYSCLOCK_ARM11 / 1000;
}

u32 linearSpaceFree(void)
{
	return 16 * 1024 * 1024;
}

bool platform_is_new_3ds(void)
{
	return true;
}

const char *platform_model_name(void)
{
	return "host";
}

const char *platform_cpu_name(void)
{
	return "host CPU";
}

u8 platform_wifi_bars(void)
{
	return 3;
}

void platform_select_bottom(void)
{
}

void platform_flush_screen(void)
{
}

/* --- Files ---------------------------------------------------------------- */

static const char *const s_logs[] = {
	DIAG_LOG_PATH, DIAG_LOG_PATH ".1", DIAG_WLOG_PATH,
	DIAG_LOG_PATH ".tmp", DIAG_LOG_PATH ".1.tmp", DIAG_WLOG_PATH ".tmp",
};
static const char *const s_snapshots[] = { DIAG_SNAPSHOT_DESKTOP, DIAG_SNAPSHOT_VIEWPORT, DIAG_SNAPSHOT_POINTER };

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static long file_size(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

static bool exists(const char *path)
{
	return file_size(path) >= 0;
}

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

static bool file_holds(const char *path, const char *text)
{
	char buf[4 * DIAG_LOG_MAX_BYTES];
	FILE *file = fopen(path, "r");
	size_t n;

	if (file == NULL) {
		return false;
	}
	n = fread(buf, 1, sizeof(buf) - 1, file);
	fclose(file);
	buf[n] = '\0';
	return strstr(buf, text) != NULL;
}

/* Every log and snapshot, as an earlier session or FreeRDP would leave them. */
static void leave_everything(void)
{
	for (size_t i = 0; i < COUNT(s_logs); i++) {
		if (!exists(s_logs[i])) {
			write_file(s_logs[i], "rdp: user DOMAIN\\user\n");
		}
	}
	for (size_t i = 0; i < COUNT(s_snapshots); i++) {
		write_file(s_snapshots[i], "BM");
	}
}

static bool none_left(void)
{
	for (size_t i = 0; i < COUNT(s_logs); i++) {
		if (exists(s_logs[i])) {
			fprintf(stderr, "  still there: %s\n", s_logs[i]);
			return false;
		}
	}
	for (size_t i = 0; i < COUNT(s_snapshots); i++) {
		if (exists(s_snapshots[i])) {
			fprintf(stderr, "  still there: %s\n", s_snapshots[i]);
			return false;
		}
	}
	return true;
}

/* --- Tests ---------------------------------------------------------------- */

/* A long session: perf lines and stage lines, far more than the limit. */
static void test_bounded(void)
{
	long worst = 0;
	bool rotated = false;

	printf("bounded while running\n");
	CHECK(diag_set_file_logging(true));
	CHECK(diag_init());
	CHECK(diag_file_logging());
	CHECK(exists(DIAG_LOG_PATH));

	s_quiet = true;
	for (int i = 0; i < 20000; i++) {
		long total;

		if (i % 7 == 0) {
			diag_stage("session", true, (u32)i, "perf line %d with a long tail to fill the file quickly ......", i);
		} else {
			diag_logf("rdp perf %d: fps 12.3 decode 4.5 ms present 6.7 ms upd 89 rects 1011 bytes 121314", i);
		}
		total = file_size(DIAG_LOG_PATH) + (exists(DIAG_LOG_PATH ".1") ? file_size(DIAG_LOG_PATH ".1") : 0);
		worst = total > worst ? total : worst;
		rotated = rotated || exists(DIAG_LOG_PATH ".1");
	}
	diag_logf("last line of the long run");
	s_quiet = false;
	diag_pump();

	printf("  largest diag.log + diag.log.1: %ld bytes, limit %d\n", worst, DIAG_LOG_MAX_BYTES);
	CHECK(rotated);
	CHECK(worst <= 2 * DIAG_LOG_MAX_BYTES + 1024);
	CHECK(file_size(DIAG_LOG_PATH) <= DIAG_LOG_MAX_BYTES + 1024);
	CHECK(file_size(DIAG_LOG_PATH ".1") <= DIAG_LOG_MAX_BYTES + 1024);
	/* Nothing lost from the file in the rotation that matters: the newest line is there. */
	CHECK(file_holds(DIAG_LOG_PATH, "last line of the long run"));
	CHECK(file_holds(DIAG_LOG_PATH, "=== continued from"));
	CHECK(file_holds(DIAG_LOG_PATH ".1", "=== continued in"));
	CHECK(s_lock_depth == 0);
}

static void test_off_deletes(void)
{
	printf("turning logging off deletes the logs\n");
	leave_everything();
	CHECK(diag_set_file_logging(false));
	CHECK(!diag_file_logging());
	CHECK(none_left());

	/* Lines with logging off reach the screen only. */
	diag_logf("screen only");
	CHECK(!exists(DIAG_LOG_PATH));

	/* On again starts a new log; off again deletes it. */
	CHECK(diag_set_file_logging(true));
	CHECK(diag_file_logging());
	diag_logf("second log");
	CHECK(file_holds(DIAG_LOG_PATH, "second log"));
	CHECK(diag_set_file_logging(false));
	CHECK(none_left());
	CHECK(s_lock_depth == 0);
}

/* A log that cannot be deleted (here a non-empty directory in its place) is reported. */
static void test_delete_fails(void)
{
	printf("a log that cannot be deleted is reported\n");
	CHECK(diag_set_file_logging(true));
	CHECK(mkdir(DIAG_WLOG_PATH, 0777) == 0);
	write_file(DIAG_WLOG_PATH "/inside", "x");
	CHECK(!diag_set_file_logging(false));
	/* Everything else still went. */
	CHECK(!exists(DIAG_LOG_PATH));
	CHECK(!exists(DIAG_LOG_PATH ".1"));
	CHECK(remove(DIAG_WLOG_PATH "/inside") == 0);
	CHECK(rmdir(DIAG_WLOG_PATH) == 0);
}

/* The next start of the app with logging off removes what an earlier run left. */
static void test_start_off(void)
{
	printf("starting with logging off deletes the logs\n");
	diag_exit();
	leave_everything();
	CHECK(diag_set_file_logging(false));
	CHECK(exists(DIAG_LOG_PATH));
	CHECK(diag_init());
	CHECK(!diag_file_logging());
	CHECK(none_left());
	diag_exit();

	/* With logging on, the start keeps the logs (and deletes only the snapshots). */
	leave_everything();
	CHECK(diag_set_file_logging(true));
	CHECK(diag_init());
	CHECK(exists(DIAG_WLOG_PATH));
	CHECK(file_holds(DIAG_LOG_PATH, "rdp: user"));
	CHECK(!exists(DIAG_SNAPSHOT_DESKTOP));
	CHECK(diag_set_file_logging(false));
	CHECK(none_left());
	diag_exit();
}

int main(void)
{
	/* diag_init() makes sdmc:/3ds and DIAG_DIR, as on the console, where sdmc: is the card. */
	mkdir("sdmc:", 0777);
	test_bounded();
	test_off_deletes();
	test_delete_fails();
	test_start_off();

	printf("%d checks, %d failed\n", s_checks, s_failures);
	return s_failures == 0 ? 0 : 1;
}
