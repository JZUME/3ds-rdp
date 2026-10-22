#ifndef DIAG_DIAG_H
#define DIAG_DIAG_H

#include <3ds.h>
#include <stdbool.h>

/*
 * Stage-based diagnostics. Lines go to the bottom screen and, while file
 * logging is on (the Settings tab), are appended to DIAG_LOG_PATH so they
 * can be read off the SD card after a test.
 *
 * Safe to call from any thread. Lines from threads other than the main one
 * are written to the file at once but reach the screen only when the main
 * thread calls diag_pump().
 *
 * Never pass credentials, passwords, hashes or session secrets to these
 * functions. Log hosts, ports, stages, timings and error codes only.
 */

#define DIAG_DIR "sdmc:/3ds/3ds-rdp"
/* Test binaries define their own log file so they never mix with the app's. */
#ifndef DIAG_LOG_PATH
#define DIAG_LOG_PATH DIAG_DIR "/diag.log"
#endif
/*
 * DIAG_LOG_PATH moves to DIAG_LOG_PATH ".1" once it passes this size, at
 * open and while it is written (T21), so the two never hold much more than
 * twice this. A host test sets its own.
 */
#ifndef DIAG_LOG_MAX_BYTES
#define DIAG_LOG_MAX_BYTES (256 * 1024)
#endif
/* FreeRDP and WinPR's own log (rdp_client.c), written only while logging is on. */
#define DIAG_WLOG_NAME "rdp-wlog.log"
#define DIAG_WLOG_PATH DIAG_DIR "/" DIAG_WLOG_NAME

/*
 * Snapshots of the remote desktop (T07, T09): a diagnostic, written only
 * when Y is pressed on the status screen with file logging on. They hold
 * whatever the remote screen showed, unencrypted, so diag_init() and
 * turning file logging off delete them (T20).
 */
#define DIAG_SNAPSHOT_DESKTOP DIAG_DIR "/desktop.bmp"
#define DIAG_SNAPSHOT_VIEWPORT DIAG_DIR "/viewport.bmp"
#define DIAG_SNAPSHOT_POINTER DIAG_DIR "/pointer.bmp"

typedef struct {
	u32 heap_used;   /* bytes allocated from the newlib heap */
	u32 heap_peak;   /* highest heap_used seen this session */
	u32 heap_arena;  /* bytes the heap has taken from the system */
	u32 linear_free; /* bytes free in the linear (GPU/DMA) heap */
	u32 heap_limit;  /* the most the heap can take: smaller on an Old 3DS (T14) */
} diag_mem;

/*
 * False if the log file should be written and could not be opened. Deletes
 * any snapshot left on the SD card, by this build or an earlier one, and
 * with file logging off the logs too (T21).
 */
bool diag_init(void);
void diag_exit(void);

/*
 * Write lines to DIAG_LOG_PATH as well as the screen (on unless turned off).
 * Before diag_init() it only decides whether diag_init() opens the file;
 * after, it opens or closes it. Turning it off deletes the snapshots and
 * every log: DIAG_LOG_PATH, its ".1", DIAG_WLOG_PATH and any ".tmp" of them
 * (T21). FreeRDP's must be closed first (rdp_log_release()). False if the
 * file could not be opened or, turning it off, a log could not be deleted.
 */
bool diag_set_file_logging(bool on);
/* The log file is open. */
bool diag_file_logging(void);

u64 diag_now_ms(void);
/* Microseconds from the same system tick, for profiling (T08). */
u64 diag_now_us(void);
void diag_mem_sample(diag_mem *out);

void diag_logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void diag_stage(const char *stage, bool ok, u32 elapsed_ms, const char *fmt, ...)
	__attribute__((format(printf, 4, 5)));

/* Main thread only: print lines other threads have logged since the last call. */
void diag_pump(void);

#endif
