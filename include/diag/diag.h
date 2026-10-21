#ifndef DIAG_DIAG_H
#define DIAG_DIAG_H

#include <3ds.h>
#include <stdbool.h>

/*
 * Stage-based diagnostics. Lines go to the bottom screen and are appended to
 * DIAG_LOG_PATH so they can be read off the SD card after a test.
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

typedef struct {
	u32 heap_used;   /* bytes allocated from the newlib heap */
	u32 heap_peak;   /* highest heap_used seen this session */
	u32 heap_arena;  /* bytes the heap has taken from the system */
	u32 linear_free; /* bytes free in the linear (GPU/DMA) heap */
	u32 heap_limit;  /* the most the heap can take: smaller on an Old 3DS (T14) */
} diag_mem;

bool diag_init(void);
void diag_exit(void);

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
