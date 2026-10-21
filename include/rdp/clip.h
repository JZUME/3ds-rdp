#ifndef RDP_CLIP_H
#define RDP_CLIP_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * Plain-text clipboard (T15): the limits, the text conversions and the
 * size guard of the clipboard channel, with nothing of FreeRDP in them, so
 * that tests/clip-host can run them. The channel itself is
 * source/rdp/rdp_clipboard.c; docs/clipboard-3ds.md has the rules.
 *
 * Text on an RDP clipboard is CF_UNICODETEXT: UTF-16LE, lines ending in
 * CR LF, with a terminating NUL. The 3DS side is UTF-8 with '\n'.
 */

/* Text the 3DS offers the host: at most this many UTF-16 code units, as the system keyboard allows. */
#define CLIP_OFFER_MAX 1024

/* Text kept from the host: its first CLIP_KEEP_MAX characters; the rest is counted, not kept. */
#define CLIP_KEEP_MAX 4096
/* UTF-8 bytes for CLIP_KEEP_MAX characters, and the terminator. */
#define CLIP_KEEP_BYTES (CLIP_KEEP_MAX * 4 + 1)

/*
 * A clipboard message larger than this is dropped as it arrives, before
 * FreeRDP buffers it: 64 KiB, so a host's text of up to about 32,000
 * characters arrives (and is cut to CLIP_KEEP_MAX), and anything larger
 * never takes more memory than this.
 */
#define CLIP_PDU_MAX (64 * 1024)

/* [MS-RDPECLIP] 2.2.1 msgType values the guard reports. */
#define CLIP_MSG_FORMAT_LIST 0x0002
#define CLIP_MSG_FORMAT_DATA_RESPONSE 0x0005

/* [MS-RDPBCGR] 2.2.6.1.1 CHANNEL_PDU_HEADER flags. */
#define CLIP_CHUNK_FIRST 0x00000001
#define CLIP_CHUNK_LAST 0x00000002

/*
 * Decode one UTF-8 sequence from s, which ends at a NUL; invalid bytes
 * become U+FFFD. Returns the bytes used (at least 1 unless *s is NUL).
 */
size_t clip_utf8_next(const char *s, u32 *out);

/*
 * UTF-8 to CF_UNICODETEXT: '\n' becomes CR LF (a '\r' already before it
 * is kept as it is), characters outside the BMP become surrogate pairs.
 * Writes at most max_units code units and a NUL after them (out holds
 * max_units + 1), stopping before a character that would not fit whole.
 * Returns the units written, the NUL not counted; *chars (if not NULL)
 * gets the characters they hold, and *cut whether the text was cut short.
 */
size_t clip_to_utf16(const char *utf8, u16 *out, size_t max_units, size_t *chars, bool *cut);

typedef struct {
	size_t chars; /* in the host's text, up to its NUL, CR LF counted as one */
	size_t kept;  /* of those, written to the output */
	bool cut;     /* kept < chars: CLIP_KEEP_MAX or the output's size */
} clip_text_info;

/*
 * CF_UNICODETEXT (bytes of UTF-16LE, with or without its NUL) to UTF-8:
 * stops at the first NUL unit, makes CR LF '\n', unpaired surrogates
 * U+FFFD, ignores an odd last byte. At most max_chars characters, and
 * only whole ones, go to out, which always ends with a NUL (out_size > 0).
 * Returns the bytes written, the NUL not counted.
 */
size_t clip_from_utf16(const u8 *data, size_t size, char *out, size_t out_size, size_t max_chars,
	clip_text_info *info);

/*
 * One screen line of UTF-8 text, for a font with ASCII only: at most cols
 * characters into line (which holds cols + 1), broken after the last space
 * that fits, or at '\n'. A tab is a space, other control characters are
 * left out, and anything outside ASCII is '?'. Returns where the next line
 * starts; at the end of text, text itself.
 */
const char *clip_wrap(const char *text, char *line, size_t cols);

/*
 * The size guard (T15). FreeRDP's channel layer gathers every message of
 * the clipboard channel into one buffer, grown to whatever length the
 * host sends. Each chunk passes through clip_guard_chunk() first: a
 * message announced (in its first chunk) as longer than CLIP_PDU_MAX is
 * dropped, every chunk of it, and the channel never sees it.
 */
typedef struct {
	bool dropping; /* inside a dropped message */
	u16 msg_type;  /* the dropped message's msgType (0 if its first chunk was too short to say) */
	u32 total;     /* its announced length */
	u32 dropped;   /* messages dropped so far */
} clip_guard;

typedef enum {
	CLIP_CHUNK_PASS,    /* hand the chunk to the channel */
	CLIP_CHUNK_DROP,    /* part of a dropped message: discard it */
	CLIP_CHUNK_DROPPED, /* discard it: it ended a dropped message (msg_type and total say which) */
} clip_chunk;

void clip_guard_reset(clip_guard *guard);
clip_chunk clip_guard_chunk(clip_guard *guard, const u8 *data, size_t size, u32 flags, size_t total);

#endif
