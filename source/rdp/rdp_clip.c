/*
 * Plain-text clipboard (T15): text conversions, line wrapping and the
 * size guard (rdp/clip.h). No FreeRDP here; the channel is rdp_clipboard.c.
 */
#include "rdp/clip.h"

#define REPLACEMENT 0xFFFD

size_t clip_utf8_next(const char *text, u32 *out)
{
	const unsigned char *s = (const unsigned char *)text;
	u32 c = s[0];
	u32 min;
	size_t n;

	if (c < 0x80) {
		*out = c;
		return c == 0 ? 0 : 1;
	}
	if ((c & 0xE0) == 0xC0) {
		n = 2;
		c &= 0x1F;
		min = 0x80;
	} else if ((c & 0xF0) == 0xE0) {
		n = 3;
		c &= 0x0F;
		min = 0x800;
	} else if ((c & 0xF8) == 0xF0) {
		n = 4;
		c &= 0x07;
		min = 0x10000;
	} else {
		*out = REPLACEMENT;
		return 1;
	}
	for (size_t i = 1; i < n; i++) {
		/* A NUL fails this too: never read past the end. */
		if ((s[i] & 0xC0) != 0x80) {
			*out = REPLACEMENT;
			return i;
		}
		c = (c << 6) | (s[i] & 0x3F);
	}
	/* Overlong forms, surrogates and anything past U+10FFFF are not characters. */
	*out = (c < min || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) ? REPLACEMENT : c;
	return n;
}

size_t clip_to_utf16(const char *utf8, u16 *out, size_t max_units, size_t *chars, bool *cut)
{
	size_t units = 0;
	size_t count = 0;
	bool stopped = false;
	u32 previous = 0;

	while (*utf8 != '\0') {
		u32 c;
		size_t need;

		utf8 += clip_utf8_next(utf8, &c);
		need = (c == '\n' && previous != '\r') ? 2 : (c >= 0x10000 ? 2 : 1);
		if (units + need > max_units) {
			stopped = true;
			break;
		}
		if (c == '\n' && previous != '\r') {
			out[units++] = '\r';
			out[units++] = '\n';
		} else if (c >= 0x10000) {
			c -= 0x10000;
			out[units++] = (u16)(0xD800 | (c >> 10));
			out[units++] = (u16)(0xDC00 | (c & 0x3FF));
			c += 0x10000;
		} else {
			out[units++] = (u16)c;
		}
		/* CR LF is one character, as it is coming back. */
		if (!(c == '\n' && previous == '\r')) {
			count++;
		}
		previous = c;
	}
	out[units] = 0;
	if (chars != NULL) {
		*chars = count;
	}
	if (cut != NULL) {
		*cut = stopped;
	}
	return units;
}

/* Bytes of UTF-8 for c, which is a character. */
static size_t utf8_length(u32 c)
{
	return c < 0x80 ? 1 : (c < 0x800 ? 2 : (c < 0x10000 ? 3 : 4));
}

static void utf8_put(char *out, u32 c)
{
	unsigned char *p = (unsigned char *)out;

	if (c < 0x80) {
		p[0] = (unsigned char)c;
	} else if (c < 0x800) {
		p[0] = (unsigned char)(0xC0 | (c >> 6));
		p[1] = (unsigned char)(0x80 | (c & 0x3F));
	} else if (c < 0x10000) {
		p[0] = (unsigned char)(0xE0 | (c >> 12));
		p[1] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
		p[2] = (unsigned char)(0x80 | (c & 0x3F));
	} else {
		p[0] = (unsigned char)(0xF0 | (c >> 18));
		p[1] = (unsigned char)(0x80 | ((c >> 12) & 0x3F));
		p[2] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
		p[3] = (unsigned char)(0x80 | (c & 0x3F));
	}
}

size_t clip_from_utf16(const u8 *data, size_t size, char *out, size_t out_size, size_t max_chars,
	clip_text_info *info)
{
	size_t units = size / 2;
	size_t written = 0;
	size_t chars = 0;
	size_t kept = 0;
	bool full = false;

	for (size_t i = 0; i < units; i++) {
		u32 c = (u32)data[2 * i] | ((u32)data[2 * i + 1] << 8);

		if (c == 0) {
			break;
		}
		if (c == '\r' && i + 1 < units && data[2 * i + 2] == '\n' && data[2 * i + 3] == 0) {
			/* CR LF: the LF stands for both. */
			continue;
		}
		if (c >= 0xD800 && c <= 0xDBFF && i + 1 < units) {
			u32 low = (u32)data[2 * i + 2] | ((u32)data[2 * i + 3] << 8);

			if (low >= 0xDC00 && low <= 0xDFFF) {
				c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
				i++;
			} else {
				c = REPLACEMENT;
			}
		} else if (c >= 0xD800 && c <= 0xDFFF) {
			c = REPLACEMENT;
		}

		chars++;
		/* Once one character is left out, so is everything after it. */
		if (!full && kept < max_chars && written + utf8_length(c) < out_size) {
			utf8_put(out + written, c);
			written += utf8_length(c);
			kept++;
		} else {
			full = true;
		}
	}
	if (out_size > 0) {
		out[written] = '\0';
	}
	if (info != NULL) {
		info->chars = chars;
		info->kept = kept;
		info->cut = kept < chars;
	}
	return written;
}

const char *clip_wrap(const char *text, char *line, size_t cols)
{
	const char *after_space = NULL;
	size_t space = 0;
	size_t n = 0;

	while (*text != '\0') {
		u32 c;
		size_t used = clip_utf8_next(text, &c);
		char ch;

		if (c == '\n') {
			text += used;
			break;
		}
		if (c == '\t') {
			c = ' ';
		}
		if (c < 0x20 || c == 0x7F) {
			text += used;
			continue;
		}
		if (n == cols) {
			if (c == ' ') {
				/* The line is full at a space: it ends here, and the space goes with it. */
				text += used;
			} else if (after_space != NULL) {
				n = space;
				text = after_space;
			}
			break;
		}
		ch = c < 0x80 ? (char)c : '?';
		if (ch == ' ' && n > 0) {
			space = n;
			after_space = text + used;
		}
		line[n++] = ch;
		text += used;
	}
	line[n] = '\0';
	return text;
}

void clip_guard_reset(clip_guard *guard)
{
	guard->dropping = false;
	guard->msg_type = 0;
	guard->total = 0;
	guard->dropped = 0;
}

clip_chunk clip_guard_chunk(clip_guard *guard, const u8 *data, size_t size, u32 flags, size_t total)
{
	if (flags & CLIP_CHUNK_FIRST) {
		/* A new message, even if a dropped one never sent its last chunk. */
		guard->dropping = total > CLIP_PDU_MAX;
		if (!guard->dropping) {
			return CLIP_CHUNK_PASS;
		}
		guard->msg_type = size >= 2 ? (u16)(data[0] | (data[1] << 8)) : 0;
		guard->total = total > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)total;
	} else if (!guard->dropping) {
		return CLIP_CHUNK_PASS;
	}

	if (flags & CLIP_CHUNK_LAST) {
		guard->dropping = false;
		guard->dropped++;
		return CLIP_CHUNK_DROPPED;
	}
	return CLIP_CHUNK_DROP;
}
