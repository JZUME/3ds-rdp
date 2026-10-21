/*
 * Host test of the T15 clipboard's pure part: the real
 * source/rdp/rdp_clip.c, built for Linux with ASan and UBSan.
 *
 *   utf8      clip_utf8_next(): every length, invalid, truncated,
 *             overlong, surrogate and out-of-range sequences
 *   to16      clip_to_utf16(): line ends, surrogate pairs, the limit
 *             (never a half character, never past the buffer)
 *   from16    clip_from_utf16(): CR LF, NUL, odd lengths, unpaired
 *             surrogates, the character limit and a small output
 *   round     random text to CF_UNICODETEXT and back is unchanged
 *   wrap      clip_wrap(): words, long words, spaces, control
 *             characters, non-ASCII, and random text
 *   guard     clip_guard_chunk(): small messages pass, large ones are
 *             dropped whole, the limit itself passes
 *
 * Buffers are allocated to their exact size, so ASan catches any write
 * past one. Exit status 0 when every check passes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>

#include "rdp/clip.h"

static int s_failures;
static int s_checks;

#define CHECK(cond)                                                                    \
	do {                                                                               \
		s_checks++;                                                                    \
		if (!(cond)) {                                                                 \
			s_failures++;                                                              \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
		}                                                                              \
	} while (0)

/* --- Helpers --------------------------------------------------------------- */

static size_t put_utf8(char *out, u32 c)
{
	if (c < 0x80) {
		out[0] = (char)c;
		return 1;
	}
	if (c < 0x800) {
		out[0] = (char)(0xC0 | (c >> 6));
		out[1] = (char)(0x80 | (c & 0x3F));
		return 2;
	}
	if (c < 0x10000) {
		out[0] = (char)(0xE0 | (c >> 12));
		out[1] = (char)(0x80 | ((c >> 6) & 0x3F));
		out[2] = (char)(0x80 | (c & 0x3F));
		return 3;
	}
	out[0] = (char)(0xF0 | (c >> 18));
	out[1] = (char)(0x80 | ((c >> 12) & 0x3F));
	out[2] = (char)(0x80 | ((c >> 6) & 0x3F));
	out[3] = (char)(0x80 | (c & 0x3F));
	return 4;
}

/* UTF-16 code units as CF_UNICODETEXT bytes. */
static u8 *le_bytes(const u16 *units, size_t count)
{
	u8 *bytes = malloc(count * 2 + 1);

	for (size_t i = 0; i < count; i++) {
		bytes[2 * i] = (u8)(units[i] & 0xFF);
		bytes[2 * i + 1] = (u8)(units[i] >> 8);
	}
	return bytes;
}

/* A random character: mostly ASCII and line ends, some Latin, CJK and emoji. */
static u32 random_char(void)
{
	switch (rand() % 10) {
	case 0:
		return '\n';
	case 1:
		return 0xA0 + (u32)(rand() % 0x100);
	case 2:
		return 0x4E00 + (u32)(rand() % 0x1000);
	case 3:
		return 0x1F600 + (u32)(rand() % 0x40);
	case 4:
		return ' ';
	default:
		return 0x21 + (u32)(rand() % 0x5E);
	}
}

/* --- utf8 ------------------------------------------------------------------- */

static void test_utf8(void)
{
	static const struct {
		const char *in;
		u32 c;
		size_t used;
	} cases[] = {
		{ "A", 'A', 1 },
		{ "\xC3\xA9", 0xE9, 2 },
		{ "\xE2\x82\xAC", 0x20AC, 3 },
		{ "\xF0\x9F\x98\x80", 0x1F600, 4 },
		{ "\x80", 0xFFFD, 1 },             /* a continuation byte alone */
		{ "\xFF", 0xFFFD, 1 },             /* never in UTF-8 */
		{ "\xC3", 0xFFFD, 1 },             /* cut off by the NUL */
		{ "\xE2\x82", 0xFFFD, 2 },         /* cut off by the NUL */
		{ "\xE2\x41", 0xFFFD, 1 },         /* not a continuation */
		{ "\xC0\x80", 0xFFFD, 2 },         /* overlong NUL */
		{ "\xE0\x80\xAF", 0xFFFD, 3 },     /* overlong '/' */
		{ "\xED\xA0\x80", 0xFFFD, 3 },     /* a surrogate */
		{ "\xF4\x90\x80\x80", 0xFFFD, 4 }, /* past U+10FFFF */
	};
	u32 c = 1;

	printf("utf8\n");
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		size_t used = clip_utf8_next(cases[i].in, &c);

		CHECK(c == cases[i].c);
		CHECK(used == cases[i].used);
	}
	CHECK(clip_utf8_next("", &c) == 0 && c == 0);
}

/* --- to16 ------------------------------------------------------------------- */

static void check_to16(const char *in, size_t max, const u16 *want, size_t want_units, size_t want_chars,
	bool want_cut)
{
	u16 *out = malloc((max + 1) * sizeof(u16));
	size_t chars = 99;
	bool cut = !want_cut;
	size_t units = clip_to_utf16(in, out, max, &chars, &cut);

	CHECK(units == want_units);
	CHECK(chars == want_chars);
	CHECK(cut == want_cut);
	CHECK(units <= max && out[units] == 0);
	CHECK(memcmp(out, want, want_units * sizeof(u16)) == 0);
	free(out);
}

static void test_to16(void)
{
	printf("to16\n");
	check_to16("abc", 16, (const u16[]){ 'a', 'b', 'c' }, 3, 3, false);
	/* '\n' is CR LF, and one character; a CR LF stays as it is. */
	check_to16("a\nb", 16, (const u16[]){ 'a', '\r', '\n', 'b' }, 4, 3, false);
	check_to16("a\r\nb", 16, (const u16[]){ 'a', '\r', '\n', 'b' }, 4, 3, false);
	check_to16("\n\n", 16, (const u16[]){ '\r', '\n', '\r', '\n' }, 4, 2, false);
	/* Outside the BMP: a surrogate pair. */
	check_to16("x\xF0\x9F\x98\x80", 16, (const u16[]){ 'x', 0xD83D, 0xDE00 }, 3, 2, false);
	check_to16("\xC3\xA9\xE2\x82\xAC", 16, (const u16[]){ 0xE9, 0x20AC }, 2, 2, false);
	/* Invalid bytes are U+FFFD. */
	check_to16("a\xFF" "b", 16, (const u16[]){ 'a', 0xFFFD, 'b' }, 3, 3, false);
	/* Exactly full is not cut; one more is. */
	check_to16("abcd", 4, (const u16[]){ 'a', 'b', 'c', 'd' }, 4, 4, false);
	check_to16("abcde", 4, (const u16[]){ 'a', 'b', 'c', 'd' }, 4, 4, true);
	/* Never half a CR LF or half a pair. */
	check_to16("ab\nc", 3, (const u16[]){ 'a', 'b' }, 2, 2, true);
	check_to16("ab\xF0\x9F\x98\x80", 3, (const u16[]){ 'a', 'b' }, 2, 2, true);
	check_to16("", 4, (const u16[]){ 0 }, 0, 0, false);
	check_to16("abc", 0, (const u16[]){ 0 }, 0, 0, true);

	/* Random text never writes past the limit. */
	for (int round = 0; round < 2000; round++) {
		char in[600];
		size_t len = 0;
		size_t max = (size_t)(rand() % 140);
		u16 *out = malloc((max + 1) * sizeof(u16));
		size_t units;
		bool cut;

		for (int i = 0; i < 100; i++) {
			len += put_utf8(in + len, random_char());
		}
		in[len] = '\0';
		units = clip_to_utf16(in, out, max, NULL, &cut);
		CHECK(units <= max && out[units] == 0);
		/* A lone high surrogate at the end would be half a pair. */
		CHECK(units == 0 || out[units - 1] < 0xD800 || out[units - 1] > 0xDBFF);
		CHECK(units == 0 || out[units - 1] != '\r');
		free(out);
	}
}

/* --- from16 ----------------------------------------------------------------- */

static void check_from16(const u16 *units, size_t count, size_t extra_byte, size_t out_size, size_t max_chars,
	const char *want, size_t want_chars, size_t want_kept)
{
	u8 *bytes = le_bytes(units, count);
	char *out = malloc(out_size);
	clip_text_info info;
	size_t len;

	bytes[count * 2] = 0x41;
	len = clip_from_utf16(bytes, count * 2 + extra_byte, out, out_size, max_chars, &info);
	CHECK(len == strlen(want));
	CHECK(strcmp(out, want) == 0);
	CHECK(info.chars == want_chars);
	CHECK(info.kept == want_kept);
	CHECK(info.cut == (want_kept < want_chars));
	free(out);
	free(bytes);
}

static void test_from16(void)
{
	u16 *many;
	u8 *bytes;
	char *out;
	clip_text_info info;

	printf("from16\n");
	check_from16((const u16[]){ 'h', 'i', 0 }, 3, 0, 16, 100, "hi", 2, 2);
	/* No NUL at all, and an odd last byte. */
	check_from16((const u16[]){ 'h', 'i' }, 2, 1, 16, 100, "hi", 2, 2);
	/* Stops at the first NUL. */
	check_from16((const u16[]){ 'a', 0, 'b', 0 }, 4, 0, 16, 100, "a", 1, 1);
	/* CR LF is '\n', one character; a CR alone stays. */
	check_from16((const u16[]){ 'a', '\r', '\n', 'b', '\r', 'c', 0 }, 7, 0, 16, 100, "a\nb\rc", 5, 5);
	check_from16((const u16[]){ 'a', '\r' }, 2, 0, 16, 100, "a\r", 2, 2);
	/* Pairs, and unpaired surrogates either way. */
	check_from16((const u16[]){ 0xD83D, 0xDE00, 0 }, 3, 0, 16, 100, "\xF0\x9F\x98\x80", 1, 1);
	check_from16((const u16[]){ 0xD83D, 'x', 0 }, 3, 0, 16, 100, "\xEF\xBF\xBDx", 2, 2);
	check_from16((const u16[]){ 0xDE00, 'x' }, 2, 0, 16, 100, "\xEF\xBF\xBDx", 2, 2);
	check_from16((const u16[]){ 'x', 0xD83D }, 2, 0, 16, 100, "x\xEF\xBF\xBD", 2, 2);
	/* The character limit. */
	check_from16((const u16[]){ 'a', 'b', 'c', 'd' }, 4, 0, 16, 2, "ab", 4, 2);
	/* A small output: only whole characters, and none after the first left out. */
	check_from16((const u16[]){ 0xE9, 0xE9, 0xE9, 'a' }, 4, 0, 6, 100, "\xC3\xA9\xC3\xA9", 4, 2);
	check_from16((const u16[]){ 'a', 'b' }, 2, 0, 1, 100, "", 2, 0);
	check_from16((const u16[]){ 0 }, 0, 0, 1, 100, "", 0, 0);

	/* More than CLIP_KEEP_MAX characters: the first ones are kept, all are counted. */
	many = malloc(5000 * sizeof(u16));
	for (int i = 0; i < 5000; i++) {
		many[i] = (u16)(0x4E00 + i % 100);
	}
	bytes = le_bytes(many, 5000);
	out = malloc(CLIP_KEEP_BYTES);
	CHECK(clip_from_utf16(bytes, 10000, out, CLIP_KEEP_BYTES, CLIP_KEEP_MAX, &info) == CLIP_KEEP_MAX * 3);
	CHECK(info.chars == 5000 && info.kept == CLIP_KEEP_MAX && info.cut);
	free(out);
	free(bytes);
	free(many);
}

/* --- round ------------------------------------------------------------------ */

static void test_round(void)
{
	printf("round\n");
	for (int round = 0; round < 2000; round++) {
		char in[800];
		size_t len = 0;
		int count = rand() % 150;
		u16 units[CLIP_OFFER_MAX + 1];
		char *back = malloc(CLIP_KEEP_BYTES);
		clip_text_info info;
		size_t chars;
		size_t n;
		u8 *bytes;
		bool cut;

		for (int i = 0; i < count; i++) {
			len += put_utf8(in + len, random_char());
		}
		in[len] = '\0';
		n = clip_to_utf16(in, units, CLIP_OFFER_MAX, &chars, &cut);
		CHECK(!cut && chars == (size_t)count);
		/* With its NUL, as it is sent. */
		bytes = le_bytes(units, n + 1);
		CHECK(clip_from_utf16(bytes, (n + 1) * 2, back, CLIP_KEEP_BYTES, CLIP_KEEP_MAX, &info) == len);
		CHECK(strcmp(back, in) == 0);
		CHECK(info.chars == (size_t)count && !info.cut);
		free(bytes);
		free(back);
	}
}

/* --- wrap ------------------------------------------------------------------- */

static void check_wrap(const char *text, size_t cols, const char *const *want, size_t count)
{
	char *line = malloc(cols + 1);
	const char *p = text;
	size_t n = 0;

	while (*p != '\0' && n < count + 2) {
		p = clip_wrap(p, line, cols);
		CHECK(n < count && strcmp(line, want[n]) == 0);
		n++;
	}
	CHECK(n == count);
	free(line);
}

static void test_wrap(void)
{
	printf("wrap\n");
	check_wrap("hello world", 5, (const char *const[]){ "hello", "world" }, 2);
	check_wrap("one two three", 7, (const char *const[]){ "one two", "three" }, 2);
	check_wrap("one two three", 8, (const char *const[]){ "one two", "three" }, 2);
	check_wrap("abcdefgh", 3, (const char *const[]){ "abc", "def", "gh" }, 3);
	check_wrap("ab cdefgh", 4, (const char *const[]){ "ab", "cdef", "gh" }, 3);
	check_wrap("a\nb\n\nc", 10, (const char *const[]){ "a", "b", "", "c" }, 4);
	check_wrap("abc\n", 3, (const char *const[]){ "abc" }, 1);
	check_wrap("a\tb\x01" "c\x7F", 10, (const char *const[]){ "a bc" }, 1);
	check_wrap("caf\xC3\xA9 \xF0\x9F\x98\x80!", 10, (const char *const[]){ "caf? ?!" }, 1);
	/* A leading space is not a place to break. */
	check_wrap(" abcdef", 3, (const char *const[]){ " ab", "cde", "f" }, 3);
	check_wrap("", 5, NULL, 0);

	/* Random text: every line fits, and the text always moves on. */
	for (int round = 0; round < 1000; round++) {
		char in[1200];
		size_t len = 0;
		size_t cols = 1 + (size_t)(rand() % 40);
		char *line = malloc(cols + 1);
		const char *p = in;
		int lines = 0;

		for (int i = 0; i < 200; i++) {
			len += put_utf8(in + len, random_char());
		}
		in[len] = '\0';
		while (*p != '\0') {
			const char *next = clip_wrap(p, line, cols);

			CHECK(next > p);
			CHECK(strlen(line) <= cols);
			p = next;
			if (++lines > 1000) {
				break;
			}
		}
		CHECK(lines <= 200);
		free(line);
	}
}

/* --- guard ------------------------------------------------------------------ */

static void test_guard(void)
{
	static const u8 data_response[] = { 0x05, 0x00, 0x01, 0x00 };
	static const u8 format_list[] = { 0x02, 0x00, 0x00, 0x00 };
	clip_guard guard;

	printf("guard\n");
	clip_guard_reset(&guard);

	/* Small messages, whole or in chunks, pass. */
	CHECK(clip_guard_chunk(&guard, format_list, 4, CLIP_CHUNK_FIRST | CLIP_CHUNK_LAST, 4) == CLIP_CHUNK_PASS);
	CHECK(clip_guard_chunk(&guard, data_response, 4, CLIP_CHUNK_FIRST, 3200) == CLIP_CHUNK_PASS);
	CHECK(clip_guard_chunk(&guard, data_response, 4, 0, 3200) == CLIP_CHUNK_PASS);
	CHECK(clip_guard_chunk(&guard, data_response, 4, CLIP_CHUNK_LAST, 3200) == CLIP_CHUNK_PASS);
	/* The limit itself passes. */
	CHECK(clip_guard_chunk(&guard, data_response, 4, CLIP_CHUNK_FIRST, CLIP_PDU_MAX) == CLIP_CHUNK_PASS);
	CHECK(clip_guard_chunk(&guard, data_response, 4, CLIP_CHUNK_LAST, CLIP_PDU_MAX) == CLIP_CHUNK_PASS);
	CHECK(guard.dropped == 0);

	/* One byte more is dropped, every chunk, and said so at its last. */
	CHECK(clip_guard_chunk(&guard, data_response, 4, CLIP_CHUNK_FIRST, CLIP_PDU_MAX + 1) == CLIP_CHUNK_DROP);
	for (int i = 0; i < 40; i++) {
		CHECK(clip_guard_chunk(&guard, data_response, 4, 0, CLIP_PDU_MAX + 1) == CLIP_CHUNK_DROP);
	}
	CHECK(clip_guard_chunk(&guard, data_response, 4, CLIP_CHUNK_LAST, CLIP_PDU_MAX + 1) == CLIP_CHUNK_DROPPED);
	CHECK(guard.msg_type == CLIP_MSG_FORMAT_DATA_RESPONSE && guard.total == CLIP_PDU_MAX + 1 && guard.dropped == 1);
	/* And the next one passes again. */
	CHECK(clip_guard_chunk(&guard, format_list, 4, CLIP_CHUNK_FIRST | CLIP_CHUNK_LAST, 4) == CLIP_CHUNK_PASS);

	/* Too large in one chunk; a first chunk too short to say its type. */
	CHECK(clip_guard_chunk(&guard, format_list, 4, CLIP_CHUNK_FIRST | CLIP_CHUNK_LAST, 1u << 30) ==
		CLIP_CHUNK_DROPPED);
	CHECK(guard.msg_type == CLIP_MSG_FORMAT_LIST && guard.total == 1u << 30 && guard.dropped == 2);
	CHECK(clip_guard_chunk(&guard, format_list, 1, CLIP_CHUNK_FIRST, 1u << 20) == CLIP_CHUNK_DROP);
	CHECK(guard.msg_type == 0);
	/* A new first chunk ends a dropped message that never sent its last. */
	CHECK(clip_guard_chunk(&guard, format_list, 4, CLIP_CHUNK_FIRST | CLIP_CHUNK_LAST, 4) == CLIP_CHUNK_PASS);
	CHECK(clip_guard_chunk(&guard, format_list, 4, 0, 4) == CLIP_CHUNK_PASS);
}

int main(void)
{
	srand(15);
	test_utf8();
	test_to16();
	test_from16();
	test_round();
	test_wrap();
	test_guard();
	printf("%d checks, %d failed\n", s_checks, s_failures);
	return s_failures ? 1 : 0;
}
