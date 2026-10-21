/*
 * MVD test for captured RDP AVC420 streams (T16). New 3DS only.
 *
 * Decodes each stream in sdmc:/3ds/3ds-rdp/avc420/ (a <stem>.h264 and
 * <stem>.idx pair from scripts/avc420-extract.py) with the New 3DS H.264
 * decoder (MVD), one access unit at a time as an RDP client would: every NAL
 * unit of the update, then one render of the picture into a linear RGB565
 * buffer. Each stream runs twice, at 268 MHz and at 804 MHz.
 *
 * Writes next to each stream:
 *   <stem>.mvd.txt     one line per access unit: index, bytes, IDR, NAL units,
 *                      worst MVD status, input copy us, NAL processing us,
 *                      render us, picture rendered (0/1); then a summary
 *   <stem>.mvd.rgb565  the rendered picture of the first access unit and of
 *                      every 30th after it, at the coded size (the pictures
 *                      tests/avc420-host/avc420-ref saves), from the 804 MHz run
 * and the log, sdmc:/3ds/3ds-rdp/mvd-test.log.
 *
 * A: run every stream. START: exit.
 */

#include <dirent.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>

#include "app_version.h"
#include "diag/diag.h"
#include "platform/platform.h"

#define STREAM_DIR DIAG_DIR "/avc420"
#define MAX_STREAMS 16
#define MAX_NAL_BYTES (1024 * 1024)
#define SAVE_EVERY 30
#define TOP_WIDTH 400
#define TOP_HEIGHT 240

typedef struct {
	u32 offset;
	u32 length;
	u8 idr;
} access_unit;

typedef struct {
	u32 count;     /* access units run: fewer than the stream's if START stopped it */
	u64 copy_us;
	u64 process_us;
	u64 render_us;
	u32 rendered;
	u32 failed_nals;
	u32 statuses[8];
	u32 *total_us; /* per access unit, for the percentiles */
} run_result;

static char s_stems[MAX_STREAMS][128];
static int s_stream_count;
static u8 *s_nal_buffer;  /* linear: MVD reads the NAL units from here */
static u16 *s_picture;    /* linear: MVD renders into here */
static u32 s_picture_bytes;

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

static void find_streams(void)
{
	DIR *dir = opendir(STREAM_DIR);
	struct dirent *entry;

	s_stream_count = 0;
	if (dir == NULL) {
		diag_logf("mvd: no %s", STREAM_DIR);
		return;
	}
	while ((entry = readdir(dir)) != NULL && s_stream_count < MAX_STREAMS) {
		size_t len = strlen(entry->d_name);
		if (len > 4 && strcmp(entry->d_name + len - 4, ".idx") == 0 && len - 4 < sizeof(s_stems[0])) {
			memcpy(s_stems[s_stream_count], entry->d_name, len - 4);
			s_stems[s_stream_count][len - 4] = '\0';
			s_stream_count++;
		}
	}
	closedir(dir);
}

static access_unit *read_index(const char *stem, u32 *count, u32 *width, u32 *height)
{
	char path[320];
	char line[256];
	access_unit *units = NULL;
	u32 capacity = 0;
	FILE *file;

	*count = *width = *height = 0;
	snprintf(path, sizeof(path), "%s/%.127s.idx", STREAM_DIR, stem);
	file = fopen(path, "r");
	if (file == NULL) {
		return NULL;
	}
	while (fgets(line, sizeof(line), file) != NULL) {
		unsigned long offset, length, w, h;
		int idr;

		if (sscanf(line, "size %lu %lu", &w, &h) == 2) {
			*width = w;
			*height = h;
		} else if (sscanf(line, "au %lu %lu %d", &offset, &length, &idr) == 3) {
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

static bool run_stream(const char *stem, const u8 *stream, const access_unit *units, u32 count, u32 width,
	u32 height, bool fast, FILE *timing, FILE *pictures, run_result *result)
{
	MVDSTD_Config config;
	diag_mem before, after;
	Result rc;
	u64 start_us;

	u32 *total_us = result->total_us;

	memset(result, 0, sizeof(*result));
	result->total_us = total_us;
	platform_set_fast_cpu(fast);
	diag_mem_sample(&before);
	start_us = now_us();
	rc = mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264, MVD_OUTPUT_RGB565, MVD_DEFAULT_WORKBUF_SIZE, NULL);
	diag_mem_sample(&after);
	diag_logf("mvd %s %s: init 0x%08lX in %lu ms, work buffer %luK, linear free %luK -> %luK", stem,
		platform_cpu_name(), (unsigned long)rc, (unsigned long)((now_us() - start_us) / 1000),
		(unsigned long)(MVD_DEFAULT_WORKBUF_SIZE / 1024), (unsigned long)(before.linear_free / 1024),
		(unsigned long)(after.linear_free / 1024));
	if (rc != 0) {
		return false;
	}

	mvdstdGenerateDefaultConfig(&config, width, height, width, height, NULL, (u32 *)s_picture, (u32 *)s_picture);
	if (timing != NULL) {
		fprintf(timing, "# %s %ux%u, %s\n# au bytes idr nals status copy_us process_us render_us rendered\n",
			stem, (unsigned)width, (unsigned)height, platform_cpu_name());
	}

	for (u32 i = 0; i < count; i++) {
		u32 pos = units[i].offset;
		u32 end = units[i].offset + units[i].length;
		u32 nal, length, nals = 0;
		u64 copy_us = 0, process_us = 0, render_us = 0;
		Result worst = MVD_STATUS_OK;
		bool slice = false;
		bool rendered = false;

		while (next_nal(stream, end, &pos, &nal, &length)) {
			u8 type = stream[nal] & 0x1F;
			u64 t0, t1, t2;

			if (length + 3 > MAX_NAL_BYTES) {
				diag_logf("mvd %s: au %lu NAL of %lu bytes is too large", stem, (unsigned long)i,
					(unsigned long)length);
				result->failed_nals++;
				continue;
			}
			/* MVD takes one NAL unit with a 3-byte start code. */
			t0 = now_us();
			s_nal_buffer[0] = 0;
			s_nal_buffer[1] = 0;
			s_nal_buffer[2] = 1;
			memcpy(s_nal_buffer + 3, stream + nal, length);
			GSPGPU_FlushDataCache(s_nal_buffer, length + 3);
			t1 = now_us();
			rc = mvdstdProcessVideoFrame(s_nal_buffer, length + 3, 0, NULL);
			t2 = now_us();
			copy_us += t1 - t0;
			process_us += t2 - t1;
			nals++;
			result->statuses[status_slot(rc)]++;
			if (!MVD_CHECKNALUPROC_SUCCESS(rc)) {
				result->failed_nals++;
				worst = rc;
				if (result->failed_nals <= 8) {
					diag_logf("mvd %s: au %lu NAL type %u (%lu bytes): 0x%08lX", stem, (unsigned long)i, type,
						(unsigned long)length, (unsigned long)rc);
				}
				continue;
			}
			if (rc != MVD_STATUS_OK && worst == MVD_STATUS_OK) {
				worst = rc;
			}
			if (type == 1 || type == 5) {
				slice = true;
			}
		}

		if (slice) {
			u64 t0 = now_us();
			rc = mvdstdRenderVideoFrame(&config, true);
			render_us = now_us() - t0;
			rendered = rc == MVD_STATUS_OK;
			if (!rendered && result->failed_nals < 8) {
				diag_logf("mvd %s: au %lu render 0x%08lX", stem, (unsigned long)i, (unsigned long)rc);
			}
		}

		result->copy_us += copy_us;
		result->process_us += process_us;
		result->render_us += render_us;
		result->rendered += rendered;
		if (result->total_us != NULL) {
			result->total_us[i] = (u32)(copy_us + process_us + render_us);
		}
		if (timing != NULL) {
			fprintf(timing, "%lu %lu %u %lu 0x%08lX %lu %lu %lu %d\n", (unsigned long)i,
				(unsigned long)units[i].length, units[i].idr, (unsigned long)nals, (unsigned long)worst,
				(unsigned long)copy_us, (unsigned long)process_us, (unsigned long)render_us, rendered);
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
		snprintf(line, sizeof(line), "mvd %.64s %s: %lu au, %lu rendered, %lu NAL failures; per au us min %lu "
			"median %lu p95 %lu max %lu", stem, platform_cpu_name(), (unsigned long)count,
			(unsigned long)r->rendered, (unsigned long)r->failed_nals, (unsigned long)sorted[0],
			(unsigned long)sorted[count / 2], (unsigned long)sorted[(count * 95) / 100 < count ? (count * 95) / 100 : count - 1],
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

static void run_all(void)
{
	find_streams();
	diag_logf("mvd: %d stream(s) in %s", s_stream_count, STREAM_DIR);

	for (int s = 0; s < s_stream_count; s++) {
		const char *stem = s_stems[s];
		u32 count, width, height, size;
		access_unit *units = read_index(stem, &count, &width, &height);
		u8 *stream = read_stream(stem, &size);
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
			continue;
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
				if (run_stream(stem, stream, units, count, width, height, pass == 1, timing, pictures, &result)) {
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
	diag_logf("mvd: done");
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
	printf("%s %s (%s)\n\n", APP_NAME, APP_VERSION, APP_MILESTONE);
	printf("Streams: %s/\n<stem>.h264 + <stem>.idx\n\nA: decode every stream\nSTART: exit\n", STREAM_DIR);

	if (!platform_is_new_3ds()) {
		diag_logf("mvd: this is not a New 3DS; MVD is New 3DS only");
	}
	s_nal_buffer = linearMemAlign(MAX_NAL_BYTES, 0x40);
	if (s_nal_buffer == NULL) {
		diag_logf("mvd: no linear memory for the NAL buffer");
	}

	while (platform_running()) {
		u32 down;

		platform_begin_frame();
		down = platform_keys_down();
		if (down & KEY_START) {
			break;
		}
		if ((down & KEY_A) && s_nal_buffer != NULL && platform_is_new_3ds()) {
			run_all();
		}
		diag_pump();
		platform_end_frame();
	}

	if (s_nal_buffer != NULL) {
		linearFree(s_nal_buffer);
	}
	diag_exit();
	platform_exit();
	return 0;
}
