/*
 * Desktop reference decoder for captured AVC420 streams (T16), for Linux.
 *
 * Decodes a stream scripts/avc420-extract.py wrote (<stem>.h264 and
 * <stem>.idx) one access unit at a time with libavcodec's H.264 decoder on
 * one thread, as an RDP client has to: each update is decoded and shown
 * before the next is asked for. For every access unit it records how long
 * decoding took and whether a picture came out at once, and it saves the
 * decoded pictures that tests/mvd-3ds also saves, so the two can be compared
 * (scripts/avc420-compare.py).
 *
 *   avc420-ref <stem> [every]
 *
 * writes <stem>.ref.txt (one line per access unit: index, bytes, IDR,
 * decode us, picture out) and <stem>.ref.yuv (I420 at the coded size, the
 * first access unit and every <every>th after it, 30 by default: the same
 * pictures tests/mvd-3ds saves), and <stem>.ref-prev.yuv with the picture
 * before each of those (the first one twice), so a decoder that shows each
 * picture an update late can be told apart from a wrong one.
 */

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>

typedef struct {
	long offset;
	long length;
	int idr;
} access_unit;

static uint64_t now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static int cmp_u64(const void *a, const void *b)
{
	uint64_t x = *(const uint64_t *)a;
	uint64_t y = *(const uint64_t *)b;
	return x < y ? -1 : x > y;
}

static access_unit *read_index(const char *path, size_t *count, int *width, int *height)
{
	char line[256];
	access_unit *units = NULL;
	size_t capacity = 0;
	FILE *file = fopen(path, "r");

	*count = 0;
	*width = *height = 0;
	if (file == NULL) {
		perror(path);
		return NULL;
	}
	while (fgets(line, sizeof(line), file) != NULL) {
		access_unit au;

		if (sscanf(line, "size %d %d", width, height) == 2) {
			continue;
		}
		if (sscanf(line, "au %ld %ld %d", &au.offset, &au.length, &au.idr) != 3) {
			continue;
		}
		if (*count == capacity) {
			capacity = capacity ? capacity * 2 : 256;
			units = realloc(units, capacity * sizeof(*units));
			if (units == NULL) {
				fclose(file);
				return NULL;
			}
		}
		units[(*count)++] = au;
	}
	fclose(file);
	return units;
}

/* Packs a decoded picture as I420 at width x height into out. */
static void pack_i420(unsigned char *out, const AVFrame *frame, int width, int height)
{
	for (int plane = 0; plane < 3; plane++) {
		int w = plane ? (width + 1) / 2 : width;
		int h = plane ? (height + 1) / 2 : height;
		for (int y = 0; y < h; y++) {
			memcpy(out, frame->data[plane] + (size_t)y * frame->linesize[plane], (size_t)w);
			out += w;
		}
	}
}

int main(int argc, char *argv[])
{
	char path[1024];
	size_t count;
	int width, height;
	int every = argc > 2 ? atoi(argv[2]) : 30;
	access_unit *units;
	unsigned char *stream;
	long stream_size;
	FILE *file;
	FILE *timing;
	FILE *pictures;
	FILE *previous;
	unsigned char *current_i420, *previous_i420;
	size_t i420_bytes;
	const AVCodec *codec;
	AVCodecContext *ctx;
	AVPacket *packet;
	AVFrame *frame;
	uint64_t *decode_us;
	size_t late = 0, failed = 0, saved = 0, wrong_size = 0;
	struct rusage usage;

	if (argc < 2 || every < 1) {
		fprintf(stderr, "usage: %s <stem> [every]\n", argv[0]);
		return 2;
	}
	snprintf(path, sizeof(path), "%s.idx", argv[1]);
	units = read_index(path, &count, &width, &height);
	if (units == NULL || count == 0 || width <= 0 || height <= 0) {
		fprintf(stderr, "%s: no access units or no size line\n", path);
		return 1;
	}

	snprintf(path, sizeof(path), "%s.h264", argv[1]);
	file = fopen(path, "rb");
	if (file == NULL) {
		perror(path);
		return 1;
	}
	fseek(file, 0, SEEK_END);
	stream_size = ftell(file);
	fseek(file, 0, SEEK_SET);
	stream = malloc((size_t)stream_size + AV_INPUT_BUFFER_PADDING_SIZE);
	if (stream == NULL || fread(stream, 1, (size_t)stream_size, file) != (size_t)stream_size) {
		fprintf(stderr, "%s: read failed\n", path);
		return 1;
	}
	memset(stream + stream_size, 0, AV_INPUT_BUFFER_PADDING_SIZE);
	fclose(file);

	codec = avcodec_find_decoder(AV_CODEC_ID_H264);
	ctx = avcodec_alloc_context3(codec);
	ctx->thread_count = 1;
	ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
	/* Pictures at the coded size, as MVD renders them; the comparison crops. */
	ctx->apply_cropping = 0;
	if (avcodec_open2(ctx, codec, NULL) < 0) {
		fprintf(stderr, "cannot open the H.264 decoder\n");
		return 1;
	}
	packet = av_packet_alloc();
	frame = av_frame_alloc();
	decode_us = calloc(count, sizeof(*decode_us));

	snprintf(path, sizeof(path), "%s.ref.txt", argv[1]);
	timing = fopen(path, "w");
	snprintf(path, sizeof(path), "%s.ref.yuv", argv[1]);
	pictures = fopen(path, "wb");
	snprintf(path, sizeof(path), "%s.ref-prev.yuv", argv[1]);
	previous = fopen(path, "wb");
	i420_bytes = (size_t)width * height + 2 * (size_t)((width + 1) / 2) * ((height + 1) / 2);
	current_i420 = calloc(1, i420_bytes);
	previous_i420 = calloc(1, i420_bytes);
	if (timing == NULL || pictures == NULL || previous == NULL || decode_us == NULL || current_i420 == NULL ||
		previous_i420 == NULL) {
		fprintf(stderr, "cannot write the results\n");
		return 1;
	}
	fprintf(timing, "# au bytes idr decode_us picture\n");

	for (size_t i = 0; i < count; i++) {
		int got = 0;
		uint64_t t0;

		if (units[i].offset < 0 || units[i].offset + units[i].length > stream_size) {
			fprintf(stderr, "access unit %zu is outside the stream\n", i);
			return 1;
		}
		packet->data = stream + units[i].offset;
		packet->size = (int)units[i].length;
		t0 = now_us();
		if (avcodec_send_packet(ctx, packet) < 0) {
			failed++;
		}
		while (avcodec_receive_frame(ctx, frame) == 0) {
			got++;
			if (frame->width == width && frame->height == height) {
				unsigned char *swap = previous_i420;
				previous_i420 = current_i420;
				current_i420 = swap;
				pack_i420(current_i420, frame, width, height);
			} else {
				wrong_size++;
			}
			av_frame_unref(frame);
		}
		decode_us[i] = now_us() - t0;
		if ((i % (size_t)every) == 0) {
			fwrite(current_i420, 1, i420_bytes, pictures);
			fwrite(i == 0 ? current_i420 : previous_i420, 1, i420_bytes, previous);
			saved++;
		}
		if (got == 0) {
			late++;
		}
		fprintf(timing, "%zu %ld %d %" PRIu64 " %d\n", i, units[i].length, units[i].idr, decode_us[i], got);
	}

	qsort(decode_us, count, sizeof(*decode_us), cmp_u64);
	getrusage(RUSAGE_SELF, &usage);
	printf("%s: %zu access units, coded %dx%d, decoded by libavcodec %s on one thread\n", argv[1], count,
		width, height, av_version_info());
	printf("  decode us: min %" PRIu64 ", median %" PRIu64 ", p95 %" PRIu64 ", max %" PRIu64 "\n", decode_us[0],
		decode_us[count / 2], decode_us[(count * 95) / 100 < count ? (count * 95) / 100 : count - 1],
		decode_us[count - 1]);
	printf("  %zu access unit(s) gave no picture at once, %zu were refused; %zu picture(s) saved\n", late, failed,
		saved);
	if (wrong_size != 0) {
		printf("  %zu picture(s) were not %dx%d and were not saved\n", wrong_size, width, height);
	}
	printf("  peak RSS %ld KiB\n", usage.ru_maxrss);

	fclose(timing);
	fclose(pictures);
	fclose(previous);
	free(current_i420);
	free(previous_i420);
	av_frame_free(&frame);
	av_packet_free(&packet);
	avcodec_free_context(&ctx);
	free(decode_us);
	free(stream);
	free(units);
	return failed != 0 || wrong_size != 0;
}
