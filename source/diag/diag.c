#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include <3ds.h>

#include "app_version.h"
#include "diag/diag.h"
#include "platform/platform.h"

/* Set by libctru at startup: the size of the heap malloc() draws from (T08 headroom). */
extern u32 __ctru_heap_size;

/*
 * Lines logged from other threads (FreeRDP's connection thread) wait here
 * until the main thread calls diag_pump(): the console is not thread-safe,
 * and consoleSelect() is global, so only the main thread may print.
 */
#define DIAG_QUEUE_LINES 32
#define DIAG_SCREEN_MAX 192

static FILE *s_log;
/* The size of DIAG_LOG_PATH while it is open, to rotate it during a run (T21). */
static long s_log_bytes;
/* Write to DIAG_LOG_PATH as well as the screen; the app turns it on from its settings. */
static bool s_to_file = true;
static bool s_ready;
static u64 s_start_ms;
static u32 s_heap_peak;
static LightLock s_lock;
static bool s_lock_ready;
static char s_queue[DIAG_QUEUE_LINES][DIAG_SCREEN_MAX];
static u32 s_queue_head;
static u32 s_queue_count;
static u32 s_queue_dropped;

/* First used on the main thread, before any other thread exists. */
static void diag_lock(void)
{
	if (!s_lock_ready) {
		LightLock_Init(&s_lock);
		s_lock_ready = true;
	}
	LightLock_Lock(&s_lock);
}

static void diag_unlock(void)
{
	LightLock_Unlock(&s_lock);
}

/* libctru returns NULL for the main thread, which it did not create. */
static bool on_main_thread(void)
{
	return threadGetCurrent() == NULL;
}

u64 diag_now_ms(void)
{
	return svcGetSystemTick() / (u64)(SYSCLOCK_ARM11 / 1000);
}

u64 diag_now_us(void)
{
	return svcGetSystemTick() / (u64)(SYSCLOCK_ARM11 / 1000000);
}

void diag_mem_sample(diag_mem *out)
{
	struct mallinfo info = mallinfo();

	if (info.uordblks > s_heap_peak) {
		s_heap_peak = info.uordblks;
	}

	out->heap_used = info.uordblks;
	out->heap_peak = s_heap_peak;
	out->heap_arena = info.arena;
	out->linear_free = linearSpaceFree();
	out->heap_limit = __ctru_heap_size;
}

static void move_log(void)
{
	remove(DIAG_LOG_PATH ".1");
	rename(DIAG_LOG_PATH, DIAG_LOG_PATH ".1");
}

static void rotate_log(void)
{
	struct stat st;

	if (stat(DIAG_LOG_PATH, &st) == 0 && st.st_size > DIAG_LOG_MAX_BYTES) {
		move_log();
	}
}

static void note_size(void)
{
	long at = ftell(s_log);

	s_log_bytes = at > 0 ? at : 0;
}

/* The log file, with its header; the caller holds the lock or no other thread exists. */
static bool open_file(void)
{
	diag_mem mem;
	char stamp[32] = "unknown time";
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);

	diag_mem_sample(&mem);
	rotate_log();
	s_log = fopen(DIAG_LOG_PATH, "a");

	if (tm != NULL) {
		strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", tm);
	}

	if (s_log != NULL) {
		fprintf(s_log, "\n=== %s %s (%s) %s, %s (%s), cpu %s, wifi %u/3 ===\n", APP_NAME, APP_VERSION, APP_MILESTONE,
			stamp, platform_is_new_3ds() ? "New 3DS" : "Old 3DS", platform_model_name(), platform_cpu_name(),
			(unsigned)platform_wifi_bars());
		fprintf(s_log, "mem start heap %luK arena %luK linear free %luK, heap limit %luK\n", mem.heap_used / 1024,
			mem.heap_arena / 1024, mem.linear_free / 1024, (unsigned long)(__ctru_heap_size / 1024));
		fflush(s_log);
		note_size();
	}

	return s_log != NULL;
}

/*
 * The open log has passed DIAG_LOG_MAX_BYTES: move it to ".1" and carry on
 * in a new one, so a long session cannot fill the SD card (T21). The
 * caller holds the lock. If the new file cannot be opened, the log stops.
 */
static void roll_file(void)
{
	fprintf(s_log, "=== continued in %s ===\n", DIAG_LOG_PATH);
	fclose(s_log);
	move_log();
	s_log = fopen(DIAG_LOG_PATH, "a");
	if (s_log != NULL) {
		fprintf(s_log, "=== continued from %s.1 ===\n", DIAG_LOG_PATH);
		fflush(s_log);
		note_size();
	}
}

static void close_file(const char *why)
{
	diag_mem mem;

	if (s_log == NULL) {
		return;
	}

	diag_mem_sample(&mem);
	fprintf(s_log, "mem end heap %luK peak %luK linear free %luK\n", mem.heap_used / 1024,
		mem.heap_peak / 1024, mem.linear_free / 1024);
	fprintf(s_log, "=== %s ===\n", why);
	fclose(s_log);
	s_log = NULL;
}

/*
 * Delete the snapshots (T20), logging which went. Takes the lock through
 * diag_logf(), so the caller must not hold it.
 */
static void remove_snapshots(const char *why)
{
	static const char *const paths[] = { DIAG_SNAPSHOT_DESKTOP, DIAG_SNAPSHOT_VIEWPORT, DIAG_SNAPSHOT_POINTER };
	static const char *const names[] = { "desktop.bmp", "viewport.bmp", "pointer.bmp" };
	char removed[48] = "";
	size_t used = 0;

	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		if (remove(paths[i]) == 0 && used < sizeof(removed)) {
			int n = snprintf(removed + used, sizeof(removed) - used, "%s%s", used ? ", " : "", names[i]);

			used += n > 0 ? (size_t)n : 0;
		}
	}
	if (used != 0) {
		diag_logf("snapshots deleted %s: %s", why, removed);
	}
}

/*
 * Delete every log the app writes, and ".tmp" leftovers of them (T21).
 * Each must be closed. False if one is still there.
 */
static bool remove_logs(unsigned *removed)
{
	static const char *const paths[] = {
		DIAG_LOG_PATH, DIAG_LOG_PATH ".1", DIAG_WLOG_PATH,
		DIAG_LOG_PATH ".tmp", DIAG_LOG_PATH ".1.tmp", DIAG_WLOG_PATH ".tmp",
	};
	bool ok = true;

	*removed = 0;
	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		struct stat st;

		if (remove(paths[i]) == 0) {
			(*removed)++;
		} else if (stat(paths[i], &st) == 0) {
			ok = false;
		}
	}
	return ok;
}

bool diag_init(void)
{
	bool ok;
	unsigned removed;

	s_start_ms = diag_now_ms();

	/* The profiles and settings live here too, whether or not there is a log. */
	mkdir("sdmc:/3ds", 0777);
	mkdir(DIAG_DIR, 0777);
	s_ready = true;

	ok = !s_to_file || open_file();
	/* Older builds wrote one at every session end, logging or not. */
	remove_snapshots("at start");
	/* Logging off means no log on the SD card, even one an earlier build left. */
	if (!s_to_file) {
		bool gone = remove_logs(&removed);

		if (!gone || removed != 0) {
			diag_logf("logs deleted at start: %u files%s", removed, gone ? "" : ", some could NOT be");
		}
	}
	return ok;
}

void diag_exit(void)
{
	close_file("session end");
	s_ready = false;
}

bool diag_set_file_logging(bool on)
{
	bool ok = true;
	unsigned removed;

	if (!s_ready) {
		s_to_file = on;
		return true;
	}
	if (!on) {
		/* While the log is still open, so it says what went. */
		remove_snapshots("with the log turned off");
	}
	diag_lock();
	s_to_file = on;
	if (on && s_log == NULL) {
		ok = open_file();
	} else if (!on) {
		close_file("log turned off");
	}
	diag_unlock();
	if (!on) {
		/* Off means gone (T21): the line below reaches the screen only. */
		ok = remove_logs(&removed);
		diag_logf("logs %s from the SD card (%u files)", ok ? "deleted" : "NOT all deleted", removed);
	}
	return ok;
}

bool diag_file_logging(void)
{
	return s_log != NULL;
}

static void print_line(const char *screen)
{
	platform_select_bottom();
	printf("%s\n", screen);
	platform_flush_screen();
}

static void write_line(const char *screen, const char *file)
{
	diag_lock();
	if (on_main_thread()) {
		print_line(screen);
	} else if (s_queue_count < DIAG_QUEUE_LINES) {
		u32 slot = (s_queue_head + s_queue_count) % DIAG_QUEUE_LINES;
		snprintf(s_queue[slot], DIAG_SCREEN_MAX, "%s", screen);
		s_queue_count++;
	} else {
		/* The file still gets every line; only the screen copy is dropped. */
		s_queue_dropped++;
	}

	if (s_log != NULL) {
		int n = fprintf(s_log, "[%8lu] %s\n", (unsigned long)(diag_now_ms() - s_start_ms), file);

		/* Flush every line so a crash or power-off still leaves the log behind. */
		fflush(s_log);
		s_log_bytes += n > 0 ? n : 0;
		if (s_log_bytes > DIAG_LOG_MAX_BYTES) {
			roll_file();
		}
	}
	diag_unlock();
}

void diag_pump(void)
{
	diag_lock();
	while (s_queue_count > 0) {
		print_line(s_queue[s_queue_head]);
		s_queue_head = (s_queue_head + 1) % DIAG_QUEUE_LINES;
		s_queue_count--;
	}
	if (s_queue_dropped > 0) {
		char note[48];
		snprintf(note, sizeof(note), "(%lu lines only in the log)", (unsigned long)s_queue_dropped);
		print_line(note);
		s_queue_dropped = 0;
	}
	diag_unlock();
}

void diag_logf(const char *fmt, ...)
{
	char line[160];
	va_list args;

	va_start(args, fmt);
	vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);

	write_line(line, line);
}

void diag_stage(const char *stage, bool ok, u32 elapsed_ms, const char *fmt, ...)
{
	char detail[160];
	char screen[192];
	char file[288];
	diag_mem mem;
	va_list args;

	va_start(args, fmt);
	vsnprintf(detail, sizeof(detail), fmt, args);
	va_end(args);

	diag_mem_sample(&mem);

	snprintf(screen, sizeof(screen), "%-7s %-4s %5lums %s", stage, ok ? "ok" : "FAIL",
		(unsigned long)elapsed_ms, detail);
	snprintf(file, sizeof(file), "%-7s %-4s %5lu ms  heap %luK peak %luK linear %luK  %s", stage,
		ok ? "ok" : "FAIL", (unsigned long)elapsed_ms, mem.heap_used / 1024, mem.heap_peak / 1024,
		mem.linear_free / 1024, detail);

	write_line(screen, file);
}
