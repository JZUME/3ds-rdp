/*
 * MVD test for captured RDP AVC420 streams (T16). New 3DS only.
 *
 * Decodes a stream from sdmc:/3ds/3ds-rdp/avc420/ (a <stem>.h264 and
 * <stem>.idx pair from scripts/avc420-extract.py or the MVD test kit) with
 * the New 3DS H.264 decoder (MVD), one access unit at a time as an RDP client
 * would, into a linear RGB565 buffer. Each run goes at 268 MHz, then at
 * 804 MHz + L2.
 *
 * How MVD is fed follows what is known to work (Core-2-Extreme's Video
 * player for 3DS): a work buffer sized by mvdstdCalculateBufferSize() for the
 * stream's level and size; parameter sets (SPS, PPS) one call each; then the
 * rest of the access unit in one call, every NAL unit with a 3-byte start
 * code; a render only if that call did not already write the picture (marker
 * bytes in the corners of the output tell). The other feeding, one NAL unit a
 * call, and leaving out SEI units can be chosen for comparison.
 *
 * MVD runs in a system module: a stream it cannot take may crash the whole
 * console. Before every MVD call the test writes what it is about to do to
 * sdmc:/3ds/3ds-rdp/mvd-progress.txt and flushes it, so after a crash the
 * file's last line names the stream, the access unit and the NAL units.
 *
 * Writes next to each stream:
 *   <stem>.mvd.txt, .mvd-268.txt
 *                      one line per access unit: index, bytes, IDR, MVD calls,
 *                      worst MVD status, copy us, process us, render us, how
 *                      the picture came (p: by the process call, r: by the
 *                      render, -: not at all); then a summary
 *   <stem>.mvd.rgb565  the picture after the first access unit and every 30th
 *                      after it, at the coded size, from the 804 MHz run
 * and the log, sdmc:/3ds/3ds-rdp/mvd-test.log.
 *
 * Up/Down: choose a stream (smallest first). A: run it. X: run them all.
 * Y: whole access unit / one NAL unit a call. B: SEI units in / left out.
 * START: exit.
 */

#include <dirent.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>

#include "app_version.h"
#include "diag/diag.h"
#include "platform/platform.h"

#define STREAM_DIR DIAG_DIR "/avc420"
#define PROGRESS_PATH DIAG_DIR "/mvd-progress.txt"
#define MAX_STREAMS 16
#define INPUT_BYTES (1024 * 1024)
#define SAVE_EVERY 30
#define TOP_WIDTH 400
#define TOP_HEIGHT 240
#define MARKER 0x11

typedef struct {
	u32 offset;
	u32 length;
	u8 idr;
} access_unit;

typedef struct {
	char stem[128];
	u32 width, height; /* coded, from the .idx */
} stream_entry;

typedef struct {
	u32 count;     /* access units run: fewer than the stream's if START stopped it */
	u64 copy_us;
	u64 process_us;
	u64 render_us;
	u32 by_process; /* pictures MVD wrote during the process call */
	u32 by_render;  /* pictures that needed a render */
	u32 missing;    /* access units with slices that gave no picture */
	u32 failed;     /* MVD calls that returned an error */
	u32 statuses[8];
	u32 *total_us; /* per access unit, for the percentiles */
} run_result;

static stream_entry s_streams[MAX_STREAMS];
static int s_stream_count;
static int s_selected;
static bool s_per_nal;   /* one NAL unit a call instead of the whole access unit */
static bool s_skip_sei;
static u8 *s_input;      /* linear: MVD reads its input from here */
static u16 *s_picture;   /* linear: MVD writes the picture here */
static u32 s_picture_bytes;
static FILE *s_progress;

static u64 now_us(void)
{
	return diag_now_us();
}

static int cmp_u32(const void *a, const void *b)
{
	u32 x = *(const u32 *)a;
	u32 y = *(const u32 *)b;
	return x < y ? -1 : x > y;
}

static int cmp_stream(const void *a, const void *b)
{
	const stream_entry *x = a, *y = b;
	u32 ax = x->width * x->height, ay = y->width * y->height;
	return ax != ay ? (ax < ay ? -1 : 1) : strcmp(x->stem, y->stem);
}

/* Written and flushed before every MVD call: after a crash, the last line says where. */
static void progress(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void progress(const char *fmt, ...)
{
	va_list args;

	if (s_progress == NULL) {
		return;
	}
	va_start(args, fmt);
	vfprintf(s_progress, fmt, args);
	va_end(args);
	fputc('\n', s_progress);
	fflush(s_progress);
}

static void read_size(const char *stem, u32 *width, u32 *height)
{
	char path[320];
	char line[128];
	FILE *file;

	*width = *height = 0;
	snprintf(path, sizeof(path), "%s/%.127s.idx", STREAM_DIR, stem);
	file = fopen(path, "r");
	if (file == NULL) {
		return;
	}
	while (fgets(line, sizeof(line), file) != NULL) {
		unsigned long w, h;
		if (sscanf(line, "size %lu %lu", &w, &h) == 2) {
			*width = w;
			*height = h;
			break;
		}
	}
	fclose(file);
}

static void find_streams(void)
{
	DIR *dir = opendir(STREAM_DIR);
	struct dirent *entry;

	s_stream_count = 0;
	if (dir == NULL) {
		return;
	}
	while ((entry = readdir(dir)) != NULL && s_stream_count < MAX_STREAMS) {
		size_t len = strlen(entry->d_name);
		if (len > 4 && strcmp(entry->d_name + len - 4, ".idx") == 0 && len - 4 < sizeof(s_streams[0].stem)) {
			stream_entry *st = &s_streams[s_stream_count];
			memcpy(st->stem, entry->d_name, len - 4);
			st->stem[len - 4] = '\0';
			read_size(st->stem, &st->width, &st->height);
			s_stream_count++;
		}
	}
	closedir(dir);
	qsort(s_streams, (size_t)s_stream_count, sizeof(s_streams[0]), cmp_stream);
}

static access_unit *read_index(const char *stem, u32 *count)
{
	char path[320];
	char line[256];
	access_unit *units = NULL;
	u32 capacity = 0;
	FILE *file;

	*count = 0;
	snprintf(path, sizeof(path), "%s/%.127s.idx", STREAM_DIR, stem);
	file = fopen(path, "r");
	if (file == NULL) {
		return NULL;
	}
	while (fgets(line, sizeof(line), file) != NULL) {
		unsigned long offset, length;
		int idr;

		if (sscanf(line, "au %lu %lu %d", &offset, &length, &idr) == 3) {
			if (*count == capacity) {
				access_unit *grown;
				capacity = capacity ? capacity * 2 : 256;
				grown = realloc(units, capacity * sizeof(*units));
				if (grown == NULL) {
					break;
				}
				units = grown;
			}
			units[*count].offset = offset;
			units[*count].length = length;
			units[*count].idr = (u8)idr;
			(*count)++;
		}
	}
	fclose(file);
	return units;
}

static u8 *read_stream(const char *stem, u32 *size)
{
	char path[320];
	FILE *file;
	long length;
	u8 *data;

	snprintf(path, sizeof(path), "%s/%.127s.h264", STREAM_DIR, stem);
	file = fopen(path, "rb");
	if (file == NULL) {
		return NULL;
	}
	fseek(file, 0, SEEK_END);
	length = ftell(file);
	fseek(file, 0, SEEK_SET);
	data = length > 0 ? malloc((size_t)length) : NULL;
	if (data != NULL && fread(data, 1, (size_t)length, file) != (size_t)length) {
		free(data);
		data = NULL;
	}
	fclose(file);
	*size = data != NULL ? (u32)length : 0;
	return data;
}

/* The next NAL unit at or after *pos in [*pos, end): its first byte after the start code and its length. */
static bool next_nal(const u8 *data, u32 end, u32 *pos, u32 *nal, u32 *length)
{
	u32 i = *pos;
	u32 start;

	while (i + 3 <= end && !(data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1)) {
		i++;
	}
	if (i + 3 > end) {
		return false;
	}
	start = i + 3;
	i = start;
	while (i + 3 <= end && !(data[i] == 0 && data[i + 1] == 0 && (data[i + 2] == 1 || data[i + 2] == 0))) {
		i++;
	}
	if (i + 3 > end) {
		i = end;
	}
	*nal = start;
	*length = i - start;
	*pos = i;
	return *length > 0;
}

/* level_idc of the stream's first SPS (its third byte after the header), or 0. */
static u8 stream_level(const u8 *stream, u32 size, u8 *profile)
{
	u32 pos = 0, nal, length;

	while (next_nal(stream, size, &pos, &nal, &length)) {
		if ((stream[nal] & 0x1F) == 7 && length >= 4) {
			*profile = stream[nal + 1];
			return stream[nal + 3];
		}
	}
	return 0;
}

static int mvd_level(u8 level_idc)
{
	switch (level_idc) {
	case 9: return MVD_H264_LEVEL_1_0B;
	case 10: return MVD_H264_LEVEL_1_0;
	case 11: return MVD_H264_LEVEL_1_1;
	case 12: return MVD_H264_LEVEL_1_2;
	case 13: return MVD_H264_LEVEL_1_3;
	case 20: return MVD_H264_LEVEL_2_0;
	case 21: return MVD_H264_LEVEL_2_1;
	case 22: return MVD_H264_LEVEL_2_2;
	case 30: return MVD_H264_LEVEL_3_0;
	case 31: return MVD_H264_LEVEL_3_1;
	case 32: return MVD_H264_LEVEL_3_2;
	case 40: return MVD_H264_LEVEL_4_0;
	case 41: return MVD_H264_LEVEL_4_1;
	case 42: return MVD_H264_LEVEL_4_2;
	case 50: return MVD_H264_LEVEL_5_0;
	case 51: return MVD_H264_LEVEL_5_1;
	case 52: return MVD_H264_LEVEL_5_2;
	default: return -1;
	}
}

/* The work buffer MVD asks for at this level and size, as the Video player for 3DS sizes it; 0 if unknown. */
static u32 work_buffer_size(u8 level_idc, u32 width, u32 height)
{
	MVDSTD_CalculateWorkBufSizeConfig config;
	int level = mvd_level(level_idc);
	u32 size = 0;

	if (level < 0) {
		return 0;
	}
	memset(&config, 0, sizeof(config));
	config.level.enable = 1;
	config.level.flag = MVD_CALC_WITH_LEVEL_FLAG_ENABLE_CALC | MVD_CALC_WITH_LEVEL_FLAG_ENABLE_EXTRA_OP |
		MVD_CALC_WITH_LEVEL_FLAG_UNK;
	config.level.level = (u8)level;
	config.width = width;
	config.height = height;
	if (R_FAILED(mvdstdCalculateBufferSize(&config, &size))) {
		return 0;
	}
	return size;
}

static int status_slot(Result status)
{
	switch (status) {
	case MVD_STATUS_OK: return 0;
	case MVD_STATUS_PARAMSET: return 1;
	case MVD_STATUS_BUSY: return 2;
	case MVD_STATUS_FRAMEREADY: return 3;
	case MVD_STATUS_INCOMPLETEPROCESSING: return 4;
	case MVD_STATUS_NALUPROCFLAG: return 5;
	default: return 7;
	}
}

/* The four corners of the output: MVD has written a picture when any of them changes. */
static void set_markers(u32 width, u32 height)
{
	u8 *p = (u8 *)s_picture;
	u32 bytes = width * height * 2;

	p[0] = p[width * 2 - 1] = p[bytes - width * 2] = p[bytes - 1] = MARKER;
	GSPGPU_FlushDataCache(p, bytes);
}

static bool markers_changed(u32 width, u32 height)
{
	u8 *p = (u8 *)s_picture;
	u32 bytes = width * height * 2;

	GSPGPU_InvalidateDataCache(p, bytes);
	return p[0] != MARKER || p[width * 2 - 1] != MARKER || p[bytes - width * 2] != MARKER || p[bytes - 1] != MARKER;
}

/* The top-left of the picture, or all of it shrunk to fit, on the top screen. */
static void show_picture(u32 width, u32 height)
{
	u16 width_fb, height_fb;
	u16 *fb = (u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &width_fb, &height_fb);
	u32 step = 1;

	while (width / step > TOP_WIDTH || height / step > TOP_HEIGHT) {
		step++;
	}
	if (fb == NULL || width_fb != TOP_HEIGHT || height_fb != TOP_WIDTH) {
		return;
	}
	for (u32 x = 0; x < TOP_WIDTH; x++) {
		for (u32 y = 0; y < TOP_HEIGHT; y++) {
			u32 sx = x * step, sy = y * step;
			fb[x * TOP_HEIGHT + (TOP_HEIGHT - 1 - y)] = (sx < width && sy < height) ? s_picture[sy * width + sx] : 0;
		}
	}
	gfxFlushBuffers();
	gfxSwapBuffers();
}

/* The status worth reporting for an access unit: the first failure, else the first that is not plain OK. */
static void note_status(Result *worst, Result rc)
{
	if (!MVD_CHECKNALUPROC_SUCCESS(*worst)) {
		return;
	}
	if (!MVD_CHECKNALUPROC_SUCCESS(rc) || *worst == MVD_STATUS_OK) {
		*worst = rc;
	}
}

/* One MVD process call on the input buffer's first `bytes`; times it and counts the status. */
static Result process(u32 bytes, run_result *result, u64 *process_us, const char *stem, u32 au, const char *what)
{
	u64 t0;
	Result rc;

	progress("%s au %lu: process %s, %lu bytes", stem, (unsigned long)au, what, (unsigned long)bytes);
	GSPGPU_FlushDataCache(s_input, bytes);
	t0 = now_us();
	rc = mvdstdProcessVideoFrame(s_input, bytes, 0, NULL);
	*process_us += now_us() - t0;
	result->statuses[status_slot(rc)]++;
	if (!MVD_CHECKNALUPROC_SUCCESS(rc)) {
		result->failed++;
		if (result->failed <= 8) {
			diag_logf("mvd %s: au %lu %s: 0x%08lX", stem, (unsigned long)au, what, (unsigned long)rc);
		}
	}
	return rc;
}

static bool run_stream(const char *stem, const u8 *stream, u32 stream_size, const access_unit *units, u32 count,
	u32 width, u32 height, bool fast, FILE *timing, FILE *pictures, run_result *result)
{
	MVDSTD_Config config;
	diag_mem before, after;
	u32 *total_us = result->total_us;
	u8 profile = 0;
	u8 level = stream_level(stream, stream_size, &profile);
	u32 calculated = work_buffer_size(level, width, height);
	u32 work = calculated != 0 ? calculated : MVD_DEFAULT_WORKBUF_SIZE;
	Result rc;
	u64 start_us;

	memset(result, 0, sizeof(*result));
	result->total_us = total_us;
	platform_set_fast_cpu(fast);
	diag_mem_sample(&before);
	progress("%s: init, %s, profile %u level %u, work buffer %luK (calculated %luK), %s%s", stem,
		platform_cpu_name(), profile, level, (unsigned long)(work / 1024), (unsigned long)(calculated / 1024),
		s_per_nal ? "one NAL a call" : "whole access unit", s_skip_sei ? ", no SEI" : "");
	start_us = now_us();
	rc = mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264, MVD_OUTPUT_RGB565, work, NULL);
	diag_mem_sample(&after);
	diag_logf("mvd %s %s: profile %u level %u.%u; work buffer %luK (calculated %luK, browser default %luK); "
		"%s%s; init 0x%08lX in %lu ms; linear free %luK -> %luK", stem, platform_cpu_name(), profile, level / 10,
		level % 10, (unsigned long)(work / 1024), (unsigned long)(calculated / 1024),
		(unsigned long)(MVD_DEFAULT_WORKBUF_SIZE / 1024), s_per_nal ? "one NAL a call" : "whole access unit",
		s_skip_sei ? ", no SEI" : "", (unsigned long)rc, (unsigned long)((now_us() - start_us) / 1000),
		(unsigned long)(before.linear_free / 1024), (unsigned long)(after.linear_free / 1024));
	if (rc != 0) {
		return false;
	}

	mvdstdGenerateDefaultConfig(&config, width, height, width, height, NULL, (u32 *)s_picture, (u32 *)s_picture);
	MVDSTD_SetConfig(&config);
	if (timing != NULL) {
		fprintf(timing, "# %s %ux%u, %s, %s%s\n# au bytes idr calls status copy_us process_us render_us how\n",
			stem, (unsigned)width, (unsigned)height, platform_cpu_name(),
			s_per_nal ? "one NAL a call" : "whole access unit", s_skip_sei ? ", no SEI" : "");
	}

	for (u32 i = 0; i < count; i++) {
		u32 pos = units[i].offset;
		u32 end = units[i].offset + units[i].length;
		u32 nal, length, filled = 0, calls = 0;
		u64 copy_us = 0, process_us = 0, render_us = 0;
		Result worst = MVD_STATUS_OK;
		bool slices = false;
		char how = '-';
		u64 t0;

		set_markers(width, height);
		t0 = now_us();
		while (next_nal(stream, end, &pos, &nal, &length)) {
			u8 type = stream[nal] & 0x1F;
			bool parameter_set = type == 7 || type == 8;

			if ((type == 6 && s_skip_sei) || type == 9) {
				continue;
			}
			if (filled + length + 3 > INPUT_BYTES) {
				diag_logf("mvd %s: au %lu is larger than the input buffer", stem, (unsigned long)i);
				break;
			}
			/* Parameter sets go one a call; the rest of the access unit together, unless one NAL a call. */
			if (parameter_set || s_per_nal) {
				if (filled != 0) {
					copy_us += now_us() - t0;
					rc = process(filled, result, &process_us, stem, i, "slices");
					calls++;
					note_status(&worst, rc);
					filled = 0;
					t0 = now_us();
				}
			}
			s_input[filled] = 0;
			s_input[filled + 1] = 0;
			s_input[filled + 2] = 1;
			memcpy(s_input + filled + 3, stream + nal, length);
			filled += length + 3;
			if (type == 1 || type == 5) {
				slices = true;
			}
			if (parameter_set || s_per_nal) {
				char what[24];
				snprintf(what, sizeof(what), "NAL type %u", type);
				copy_us += now_us() - t0;
				rc = process(filled, result, &process_us, stem, i, what);
				calls++;
				note_status(&worst, rc);
				filled = 0;
				t0 = now_us();
			}
		}
		if (filled != 0) {
			copy_us += now_us() - t0;
			rc = process(filled, result, &process_us, stem, i, "slices");
			calls++;
			note_status(&worst, rc);
		}

		if (slices) {
			if (markers_changed(width, height)) {
				how = 'p';
				result->by_process++;
			} else {
				progress("%s au %lu: render", stem, (unsigned long)i);
				t0 = now_us();
				rc = mvdstdRenderVideoFrame(&config, true);
				render_us = now_us() - t0;
				if (rc == MVD_STATUS_OK && markers_changed(width, height)) {
					how = 'r';
					result->by_render++;
				} else {
					result->missing++;
					if (result->missing <= 8) {
						diag_logf("mvd %s: au %lu gave no picture (render 0x%08lX)", stem, (unsigned long)i,
							(unsigned long)rc);
					}
				}
			}
		}

		result->copy_us += copy_us;
		result->process_us += process_us;
		result->render_us += render_us;
		if (result->total_us != NULL) {
			result->total_us[i] = (u32)(copy_us + process_us + render_us);
		}
		if (timing != NULL) {
			fprintf(timing, "%lu %lu %u %lu 0x%08lX %lu %lu %lu %c\n", (unsigned long)i,
				(unsigned long)units[i].length, units[i].idr, (unsigned long)calls, (unsigned long)worst,
				(unsigned long)copy_us, (unsigned long)process_us, (unsigned long)render_us, how);
		}
		/* Outside the timed part: save and show what came out. */
		if ((i % SAVE_EVERY) == 0) {
			GSPGPU_InvalidateDataCache(s_picture, s_picture_bytes);
			if (pictures != NULL) {
				fwrite(s_picture, 1, width * height * 2, pictures);
			}
			show_picture(width, height);
		}
		if ((i % 16) == 0) {
			hidScanInput();
			if (hidKeysDown() & KEY_START) {
				diag_logf("mvd %s: stopped at au %lu", stem, (unsigned long)i);
				count = i + 1;
				break;
			}
		}
	}
	result->count = count;

	progress("%s: exit", stem);
	mvdstdExit();
	diag_mem_sample(&after);
	diag_logf("mvd %s %s: linear free after exit %luK", stem, platform_cpu_name(),
		(unsigned long)(after.linear_free / 1024));
	return true;
}

static void report(const char *stem, const access_unit *units, const run_result *r, FILE *timing)
{
	u32 count = r->count;
	u32 *sorted = count > 0 ? malloc(count * sizeof(u32)) : NULL;
	u32 bytes = 0;
	char line[400];

	for (u32 i = 0; i < count; i++) {
		bytes += units[i].length;
	}
	if (sorted != NULL && r->total_us != NULL) {
		memcpy(sorted, r->total_us, count * sizeof(u32));
		qsort(sorted, count, sizeof(u32), cmp_u32);
		snprintf(line, sizeof(line), "mvd %.64s %s: %lu au, pictures %lu by process + %lu by render, %lu missing, "
			"%lu failed calls; per au us min %lu median %lu p95 %lu max %lu", stem, platform_cpu_name(),
			(unsigned long)count, (unsigned long)r->by_process, (unsigned long)r->by_render,
			(unsigned long)r->missing, (unsigned long)r->failed, (unsigned long)sorted[0],
			(unsigned long)sorted[count / 2],
			(unsigned long)sorted[(count * 95) / 100 < count ? (count * 95) / 100 : count - 1],
			(unsigned long)sorted[count - 1]);
		diag_logf("%s", line);
		if (timing != NULL) {
			fprintf(timing, "# %s\n", line);
		}
	}
	snprintf(line, sizeof(line), "mvd %.64s %s: copy %llu ms, process %llu ms, render %llu ms for %lu KiB; "
		"status ok %lu param %lu busy %lu ready %lu incomplete %lu flag %lu other %lu", stem, platform_cpu_name(),
		r->copy_us / 1000, r->process_us / 1000, r->render_us / 1000, (unsigned long)(bytes / 1024),
		(unsigned long)r->statuses[0], (unsigned long)r->statuses[1], (unsigned long)r->statuses[2],
		(unsigned long)r->statuses[3], (unsigned long)r->statuses[4], (unsigned long)r->statuses[5],
		(unsigned long)r->statuses[7]);
	diag_logf("%s", line);
	if (timing != NULL) {
		fprintf(timing, "# %s\n", line);
	}
	free(sorted);
}

static void run_one(const stream_entry *entry)
{
	const char *stem = entry->stem;
	u32 count, size;
	access_unit *units = read_index(stem, &count);
	u8 *stream = read_stream(stem, &size);
	u32 width = entry->width, height = entry->height;
	bool ok = units != NULL && stream != NULL && count > 0 && width > 0 && height > 0;
	run_result result;
	char path[320];

	for (u32 i = 0; ok && i < count; i++) {
		ok = units[i].offset + units[i].length <= size;
	}
	if (!ok) {
		diag_logf("mvd %s: unreadable or inconsistent .idx/.h264", stem);
		free(units);
		free(stream);
		return;
	}
	diag_logf("mvd %s: %lu au, coded %lux%lu, %lu KiB", stem, (unsigned long)count, (unsigned long)width,
		(unsigned long)height, (unsigned long)(size / 1024));

	s_picture_bytes = width * height * 2;
	s_picture = linearMemAlign(s_picture_bytes, 0x40);
	result.total_us = calloc(count, sizeof(u32));
	if (s_picture == NULL || result.total_us == NULL) {
		diag_logf("mvd %s: no memory for a %lux%lu picture", stem, (unsigned long)width, (unsigned long)height);
	} else {
		/* 268 MHz first, then 804 MHz: the pictures come from the second run. */
		for (int pass = 0; pass < 2; pass++) {
			FILE *timing, *pictures = NULL;

			snprintf(path, sizeof(path), "%s/%.127s.mvd%s.txt", STREAM_DIR, stem, pass ? "" : "-268");
			timing = fopen(path, "w");
			if (pass == 1) {
				snprintf(path, sizeof(path), "%s/%.127s.mvd.rgb565", STREAM_DIR, stem);
				pictures = fopen(path, "wb");
			}
			memset(s_picture, 0, s_picture_bytes);
			GSPGPU_FlushDataCache(s_picture, s_picture_bytes);
			if (run_stream(stem, stream, size, units, count, width, height, pass == 1, timing, pictures, &result)) {
				report(stem, units, &result, timing);
			}
			if (timing != NULL) {
				fclose(timing);
			}
			if (pictures != NULL) {
				fclose(pictures);
			}
			diag_pump();
		}
	}
	platform_set_fast_cpu(false);
	free(result.total_us);
	if (s_picture != NULL) {
		linearFree(s_picture);
		s_picture = NULL;
	}
	free(units);
	free(stream);
}

static void draw_menu(void)
{
	platform_select_top();
	consoleClear();
	printf("%s %s (%s)\n\n", APP_NAME, APP_VERSION, APP_MILESTONE);
	if (s_stream_count == 0) {
		printf("No streams in %s/\n(<stem>.h264 + <stem>.idx)\n", STREAM_DIR);
	}
	for (int i = 0; i < s_stream_count; i++) {
		printf("%s %-28.28s %4lux%-4lu\n", i == s_selected ? ">" : " ", s_streams[i].stem,
			(unsigned long)s_streams[i].width, (unsigned long)s_streams[i].height);
	}
	printf("\nUp/Down: choose  A: run it  X: run all\n");
	printf("Y: feed  %s\n", s_per_nal ? "one NAL unit a call" : "whole access unit");
	printf("B: SEI   %s\n", s_skip_sei ? "left out" : "sent");
	printf("START: exit\n\nIf the console crashes, send\n%s\nwith mvd-test.log.\n", PROGRESS_PATH);
	platform_select_bottom();
}

static void start_progress(void)
{
	s_progress = fopen(PROGRESS_PATH, "w");
	progress("# what the MVD test was about to do; after a crash, the last line says where");
}

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;

	if (!platform_init()) {
		return 1;
	}
	if (!diag_init()) {
		diag_logf("SD log unavailable; screen only");
	}
	if (!platform_is_new_3ds()) {
		diag_logf("mvd: this is not a New 3DS; MVD is New 3DS only");
	}
	s_input = linearMemAlign(INPUT_BYTES, 0x40);
	if (s_input == NULL) {
		diag_logf("mvd: no linear memory for the input buffer");
	}
	find_streams();
	diag_logf("mvd: %d stream(s) in %s", s_stream_count, STREAM_DIR);
	draw_menu();

	while (platform_running()) {
		u32 down;
		bool ready = s_input != NULL && platform_is_new_3ds() && s_stream_count > 0;

		platform_begin_frame();
		down = platform_keys_down();
		if (down & KEY_START) {
			break;
		}
		if (down & (KEY_UP | KEY_DOWN) && s_stream_count > 0) {
			s_selected = (s_selected + ((down & KEY_DOWN) ? 1 : s_stream_count - 1)) % s_stream_count;
			draw_menu();
		} else if (down & KEY_Y) {
			s_per_nal = !s_per_nal;
			draw_menu();
		} else if (down & KEY_B) {
			s_skip_sei = !s_skip_sei;
			draw_menu();
		} else if ((down & (KEY_A | KEY_X)) && ready) {
			start_progress();
			if (down & KEY_A) {
				run_one(&s_streams[s_selected]);
			} else {
				for (int i = 0; i < s_stream_count; i++) {
					run_one(&s_streams[i]);
				}
			}
			progress("# done");
			fclose(s_progress);
			s_progress = NULL;
			diag_logf("mvd: done");
			draw_menu();
		}
		diag_pump();
		platform_end_frame();
	}

	if (s_input != NULL) {
		linearFree(s_input);
	}
	diag_exit();
	platform_exit();
	return 0;
}
