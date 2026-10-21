/*
 * AVC420 capture client (T16), for Linux and Windows.
 *
 * A FreeRDP client with the graphics pipeline that decodes like any other
 * (FreeRDP's GDI; H.264 through FFmpeg on Linux, Media Foundation on Windows)
 * and records what the host sends:
 *
 *   <out>/streams/<name>-<n>.h264, .idx
 *       the AVC420 updates of each surface and picture size, ready for
 *       tests/mvd-3ds and tests/avc420-host/avc420-ref (the files
 *       scripts/avc420-extract.py writes from <out>/raw)
 *   <out>/raw/<seq>.raw
 *       every surface command, any codec, in the format of FreeRDP's GFX
 *       frame dump (libfreerdp/gdi/gfx.c, dump_cmd()) plus three lines:
 *         t_us: microseconds from connecting to the command reaching the GDI
 *         decode_us: how long FreeRDP's GDI took over it (decode, colour
 *                    conversion, the copy into the surface)
 *         status: the GDI's result, 0 for success
 *   <out>/summary.txt
 *       the commands per codec, the streams written, decode failures
 *   <out>/activity.txt
 *       when each step of the scripted activity was sent (same clock as t_us)
 *
 * FreeRDP's own Sample client cannot be used: it turns client decoding off,
 * so the GDI never sees a surface command.
 *
 *   avc420-capture [--out DIR] [--seconds N] [--name NAME] [--no-activity]
 *       <FreeRDP options>
 *   avc420-capture --out win-800x480 --name win800 /v:host /u:user /cert:tofu \
 *       /gfx:AVC420 /size:800x480 /bpp:32
 *
 * DIR (default avc420-capture) must not exist yet. The session has no window,
 * so nobody can use it while it is captured: unless --no-activity is given,
 * the client acts as a user itself, with keystrokes a Windows host
 * understands (a Command Prompt opened with Win+R, typing, a long scrolling
 * listing, the window snapped and maximised, then closed), and the session
 * lasts 75 s. With --no-activity it lasts --seconds, or until the host ends
 * it. The password is asked for on the terminal when /p is not given and is
 * never written anywhere.
 *
 * An AVC420 update the GDI cannot decode is still recorded, and the session
 * carries on: the capture is the point, not the picture.
 */

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if defined(_WIN32)
#include <direct.h>
#endif

#include <freerdp/channels/channels.h>
#include <freerdp/channels/rdpgfx.h>
#include <freerdp/client.h>
#include <freerdp/client/channels.h>
#include <freerdp/client/cmdline.h>
#include <freerdp/client/rdpgfx.h>
#include <freerdp/crypto/crypto.h>
#include <freerdp/event.h>
#include <freerdp/freerdp.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/input.h>
#include <freerdp/scancode.h>
#include <winpr/synch.h>
#include <winpr/sysinfo.h>

#define MAX_SEGMENTS 32
#define CODEC_SLOTS 16

typedef struct {
	rdpClientContext common;
} capture_context;

/* One output stream: the AVC420 updates of one surface at one picture size. */
typedef struct {
	bool open;
	UINT32 surface;
	unsigned width, height; /* coded, from the SPS; 0 until one is seen */
	FILE *h264;
	FILE *idx;
	uint64_t offset;
	uint64_t units;
} segment;

static char s_dir[512];
static const char *s_name = "stream";
static uint64_t s_start_us;
static uint64_t s_seq;
static uint32_t s_frame_id;
static uint64_t s_commands, s_avc420, s_unwritten, s_decode_failed;
static uint64_t s_codec_counts[CODEC_SLOTS];
static segment s_segments[MAX_SEGMENTS];
static int s_segment_count;
static RdpgfxClientContext *s_gfx;
static pcRdpgfxSurfaceCommand s_gdi_surface_command;
static pcRdpgfxStartFrame s_gdi_start_frame;

static uint64_t now_us(void)
{
	return winpr_GetTickCount64NS() / 1000u;
}

static int make_dir(const char *path)
{
#if defined(_WIN32)
	return _mkdir(path);
#else
	return mkdir(path, 0755);
#endif
}

/* --- H.264 sequence parameter set: just the picture size ------------------- */

typedef struct {
	const uint8_t *data;
	size_t size;
	size_t bit;
} bits;

static unsigned read_bits(bits *b, unsigned n)
{
	unsigned value = 0;

	while (n-- > 0) {
		size_t byte = b->bit >> 3;
		unsigned v = byte < b->size ? (b->data[byte] >> (7 - (b->bit & 7))) & 1 : 0;
		value = (value << 1) | v;
		b->bit++;
	}
	return value;
}

static unsigned read_ue(bits *b)
{
	unsigned zeros = 0;

	while (read_bits(b, 1) == 0 && zeros < 32) {
		zeros++;
	}
	return zeros >= 32 ? 0 : (1u << zeros) - 1 + read_bits(b, zeros);
}

static int read_se(bits *b)
{
	unsigned k = read_ue(b);
	return (k & 1) ? (int)((k + 1) / 2) : -(int)(k / 2);
}

/* Coded and shown size from an SPS NAL unit (header byte included). */
static bool parse_sps(const uint8_t *nal, size_t length, unsigned size[4])
{
	uint8_t rbsp[256];
	size_t n = 0;
	int zeros = 0;
	bits b;
	unsigned profile, chroma = 1, width_mbs, height_units, frame_mbs_only, crop[4] = { 0, 0, 0, 0 };

	/* Remove emulation prevention; the fields needed are in the first bytes. */
	for (size_t i = 1; i < length && n < sizeof(rbsp); i++) {
		if (zeros >= 2 && nal[i] == 3) {
			zeros = 0;
			continue;
		}
		rbsp[n++] = nal[i];
		zeros = nal[i] == 0 ? zeros + 1 : 0;
	}
	b.data = rbsp;
	b.size = n;
	b.bit = 0;

	profile = read_bits(&b, 8);
	read_bits(&b, 16); /* constraint flags, level */
	read_ue(&b);       /* seq_parameter_set_id */
	if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 || profile == 83 ||
		profile == 86 || profile == 118 || profile == 128 || profile == 138 || profile == 139 || profile == 134 ||
		profile == 135) {
		chroma = read_ue(&b);
		if (chroma == 3) {
			read_bits(&b, 1);
		}
		read_ue(&b);
		read_ue(&b);
		read_bits(&b, 1);
		if (read_bits(&b, 1)) { /* scaling matrices */
			for (int i = 0; i < (chroma != 3 ? 8 : 12); i++) {
				if (read_bits(&b, 1)) {
					int last = 8, next = 8;
					for (int j = 0; j < (i < 6 ? 16 : 64); j++) {
						if (next != 0) {
							next = (last + read_se(&b) + 256) % 256;
						}
						last = next == 0 ? last : next;
					}
				}
			}
		}
	}
	read_ue(&b); /* log2_max_frame_num_minus4 */
	switch (read_ue(&b)) {
	case 0:
		read_ue(&b);
		break;
	case 1: {
		unsigned cycle;
		read_bits(&b, 1);
		read_se(&b);
		read_se(&b);
		cycle = read_ue(&b);
		for (unsigned i = 0; i < cycle && i < 256; i++) {
			read_se(&b);
		}
		break;
	}
	default:
		break;
	}
	read_ue(&b);       /* max_num_ref_frames */
	read_bits(&b, 1);  /* gaps_in_frame_num_value_allowed_flag */
	width_mbs = read_ue(&b) + 1;
	height_units = read_ue(&b) + 1;
	frame_mbs_only = read_bits(&b, 1);
	if (!frame_mbs_only) {
		read_bits(&b, 1);
	}
	read_bits(&b, 1); /* direct_8x8_inference_flag */
	if (read_bits(&b, 1)) {
		for (int i = 0; i < 4; i++) {
			crop[i] = read_ue(&b);
		}
	}
	size[0] = width_mbs * 16;
	size[1] = height_units * 16 * (frame_mbs_only ? 1 : 2);
	{
		unsigned unit_x = chroma == 0 || chroma == 3 ? 1 : 2;
		unsigned unit_y = (chroma == 1 ? 2 : 1) * (frame_mbs_only ? 1 : 2);
		size[2] = size[0] - unit_x * (crop[0] + crop[1]);
		size[3] = size[1] - unit_y * (crop[2] + crop[3]);
	}
	return width_mbs > 0 && size[2] <= size[0] && size[3] <= size[1];
}

/* The first SPS in an Annex B access unit, if any. */
static bool find_sps(const uint8_t *au, size_t length, unsigned size[4])
{
	for (size_t i = 0; i + 4 <= length; i++) {
		if (au[i] == 0 && au[i + 1] == 0 && au[i + 2] == 1) {
			size_t start = i + 3;
			size_t end = start;
			while (end + 3 <= length && !(au[end] == 0 && au[end + 1] == 0 && (au[end + 2] <= 1))) {
				end++;
			}
			if (end + 3 > length) {
				end = length;
			}
			if (start < length && (au[start] & 0x1F) == 7) {
				return parse_sps(au + start, end - start, size);
			}
			i = start - 1;
		}
	}
	return false;
}

static bool has_idr(const uint8_t *au, size_t length)
{
	for (size_t i = 0; i + 3 < length; i++) {
		if (au[i] == 0 && au[i + 1] == 0 && au[i + 2] == 1 && (au[i + 3] & 0x1F) == 5) {
			return true;
		}
	}
	return false;
}

/* --- Writing ---------------------------------------------------------------- */

static segment *segment_for(UINT32 surface, const unsigned *size)
{
	segment *current = NULL;
	char path[700];

	for (int i = 0; i < s_segment_count; i++) {
		if (s_segments[i].open && s_segments[i].surface == surface) {
			current = &s_segments[i];
		}
	}
	if (current != NULL && (size == NULL || current->width == 0 ||
		(current->width == size[0] && current->height == size[1]))) {
		return current;
	}
	/* A new surface, or a new picture size on this one: a new stream. */
	if (current != NULL) {
		fclose(current->h264);
		fclose(current->idx);
		current->open = false;
	}
	if (s_segment_count == MAX_SEGMENTS) {
		return NULL;
	}
	current = &s_segments[s_segment_count];
	memset(current, 0, sizeof(*current));
	snprintf(path, sizeof(path), "%s/streams/%s-%d.h264", s_dir, s_name, s_segment_count);
	current->h264 = fopen(path, "wb");
	snprintf(path, sizeof(path), "%s/streams/%s-%d.idx", s_dir, s_name, s_segment_count);
	current->idx = fopen(path, "w");
	if (current->h264 == NULL || current->idx == NULL) {
		if (current->h264 != NULL) {
			fclose(current->h264);
		}
		if (current->idx != NULL) {
			fclose(current->idx);
		}
		return NULL;
	}
	fprintf(current->idx, "avc420 1\n");
	current->open = true;
	current->surface = surface;
	s_segment_count++;
	return current;
}

/* RDPGFX_AVC420_BITMAP_STREAM: the metablock, then the access unit. */
static void write_stream(const RDPGFX_SURFACE_COMMAND *cmd, uint64_t t_us)
{
	const uint8_t *data = cmd->data;
	uint32_t rects;
	size_t header;
	const uint8_t *au;
	size_t length;
	unsigned size[4];
	bool sps;
	segment *seg;

	if (cmd->length < 4) {
		return;
	}
	rects = (uint32_t)data[0] | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
	header = 4 + (size_t)rects * 10;
	if (rects > cmd->length || header > cmd->length) {
		return;
	}
	au = data + header;
	length = cmd->length - header;
	sps = find_sps(au, length, size);
	seg = segment_for(cmd->surfaceId, sps ? size : NULL);
	if (seg == NULL) {
		s_unwritten++;
		return;
	}
	if (sps && seg->width == 0) {
		seg->width = size[0];
		seg->height = size[1];
		fprintf(seg->idx, "size %u %u %u %u\n", size[0], size[1], size[2], size[3]);
	}
	if (fwrite(au, 1, length, seg->h264) != length) {
		s_unwritten++;
	}
	fprintf(seg->idx, "au %" PRIu64 " %zu %d %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32
		" %" PRIu64 "\n", seg->offset, length, has_idr(au, length) ? 1 : 0, s_frame_id, cmd->left, cmd->top,
		cmd->right, cmd->bottom, rects, t_us);
	seg->offset += length;
	seg->units++;
}

static void write_raw(const RDPGFX_SURFACE_COMMAND *cmd, uint64_t t_us, uint64_t decode_us, UINT status)
{
	char path[700];
	char *data;
	FILE *file;

	snprintf(path, sizeof(path), "%s/raw/%08" PRIx64 ".raw", s_dir, s_seq++);
	file = fopen(path, "w");
	if (file == NULL) {
		s_unwritten++;
		return;
	}
	fprintf(file, "frameid: %" PRIu32 "\n", s_frame_id);
	fprintf(file, "surfaceId: %" PRIu32 "\n", cmd->surfaceId);
	fprintf(file, "codecId: %" PRIu32 "\n", cmd->codecId);
	fprintf(file, "contextId: %" PRIu32 "\n", cmd->contextId);
	fprintf(file, "format: %" PRIu32 "\n", cmd->format);
	fprintf(file, "left: %" PRIu32 "\n", cmd->left);
	fprintf(file, "top: %" PRIu32 "\n", cmd->top);
	fprintf(file, "right: %" PRIu32 "\n", cmd->right);
	fprintf(file, "bottom: %" PRIu32 "\n", cmd->bottom);
	fprintf(file, "width: %" PRIu32 "\n", cmd->width);
	fprintf(file, "height: %" PRIu32 "\n", cmd->height);
	fprintf(file, "length: %" PRIu32 "\n", cmd->length);
	fprintf(file, "t_us: %" PRIu64 "\n", t_us);
	fprintf(file, "decode_us: %" PRIu64 "\n", decode_us);
	fprintf(file, "status: %u\n", status);
	data = crypto_base64_encode_ex(cmd->data, cmd->length, FALSE);
	fprintf(file, "data: %s\n", data != NULL ? data : "");
	free(data);
	if (fclose(file) != 0) {
		s_unwritten++;
	}
}

static const char *codec_name(UINT32 codec)
{
	switch (codec) {
	case RDPGFX_CODECID_UNCOMPRESSED: return "uncompressed";
	case RDPGFX_CODECID_CAVIDEO: return "RemoteFX";
	case RDPGFX_CODECID_CLEARCODEC: return "ClearCodec";
	case RDPGFX_CODECID_CAPROGRESSIVE: return "progressive";
	case RDPGFX_CODECID_PLANAR: return "planar";
	case RDPGFX_CODECID_AVC420: return "AVC420";
	case RDPGFX_CODECID_ALPHA: return "alpha";
	case RDPGFX_CODECID_CAPROGRESSIVE_V2: return "progressive v2";
	case RDPGFX_CODECID_AVC444: return "AVC444";
	case RDPGFX_CODECID_AVC444v2: return "AVC444v2";
	default: return "other";
	}
}

static void write_summary(FILE *out)
{
	fprintf(out, "%" PRIu64 " surface command(s), %" PRIu64 " AVC420\n", s_commands, s_avc420);
	for (UINT32 codec = 0; codec < CODEC_SLOTS; codec++) {
		if (s_codec_counts[codec] != 0) {
			fprintf(out, "  %s (0x%04" PRIX32 "): %" PRIu64 "\n", codec_name(codec), codec, s_codec_counts[codec]);
		}
	}
	for (int i = 0; i < s_segment_count; i++) {
		fprintf(out, "  streams/%s-%d: surface %" PRIu32 ", %ux%u, %" PRIu64 " update(s), %" PRIu64 " bytes\n", s_name,
			i, s_segments[i].surface, s_segments[i].width, s_segments[i].height, s_segments[i].units,
			s_segments[i].offset);
	}
	if (s_decode_failed != 0) {
		fprintf(out, "  %" PRIu64 " AVC420 update(s) did not decode on this machine (recorded anyway)\n",
			s_decode_failed);
	}
	if (s_unwritten != 0) {
		fprintf(out, "  %" PRIu64 " write(s) failed\n", s_unwritten);
	}
}

/* --- Scripted activity --------------------------------------------------------- */

/*
 * What a user would do at a desktop, as keystrokes: layout-independent text
 * (Unicode key events) and a few scan codes (Win, R, Enter, Ctrl+C, arrows).
 * Times are from connecting; the first 15 s leave a new session time to sign
 * in and settle, and the last steps leave it as it was.
 */
typedef enum { STEP_CHORD, STEP_KEY, STEP_TEXT } step_kind;

typedef struct {
	unsigned at_ms;
	step_kind kind;
	DWORD modifier; /* STEP_CHORD: held while key is pressed */
	DWORD key;
	const char *text; /* STEP_TEXT: typed at TYPE_MS a character; \n is Enter */
	const char *what;
} step;

#define TYPE_MS 80
#define ACTIVITY_SECONDS 75

static const step s_steps[] = {
	{ 15000, STEP_CHORD, RDP_SCANCODE_LWIN, RDP_SCANCODE_KEY_R, NULL, "Win+R (Run)" },
	{ 17000, STEP_TEXT, 0, 0, "cmd\n", "open a Command Prompt" },
	{ 20000, STEP_TEXT, 0, 0, "echo The quick brown fox jumps over the lazy dog 0123456789\n", "typing" },
	{ 26000, STEP_TEXT, 0, 0, "echo Remote Desktop from a Nintendo 3DS\n", "typing" },
	{ 30000, STEP_TEXT, 0, 0, "dir /s %SystemRoot%\\System32\n", "a long scrolling listing" },
	{ 42000, STEP_CHORD, RDP_SCANCODE_LCONTROL, RDP_SCANCODE_KEY_C, NULL, "Ctrl+C (stop the listing)" },
	{ 43500, STEP_TEXT, 0, 0, "cls\n", "clear the window" },
	{ 46000, STEP_CHORD, RDP_SCANCODE_LWIN, RDP_SCANCODE_UP, NULL, "Win+Up (maximise)" },
	{ 49000, STEP_CHORD, RDP_SCANCODE_LWIN, RDP_SCANCODE_DOWN, NULL, "Win+Down (restore)" },
	{ 52000, STEP_CHORD, RDP_SCANCODE_LWIN, RDP_SCANCODE_LEFT, NULL, "Win+Left (snap left)" },
	{ 55000, STEP_CHORD, RDP_SCANCODE_LWIN, RDP_SCANCODE_RIGHT, NULL, "Win+Right (snap right)" },
	{ 58000, STEP_CHORD, RDP_SCANCODE_LWIN, RDP_SCANCODE_DOWN, NULL, "Win+Down (restore)" },
	{ 61000, STEP_TEXT, 0, 0, "exit\n", "close the Command Prompt" },
	{ 63000, STEP_KEY, 0, 0, NULL, "idle to the end" },
};

static size_t s_step;
static size_t s_char;
static uint64_t s_next_char_us;
static FILE *s_activity;

static void key(rdpInput *input, DWORD code)
{
	freerdp_input_send_keyboard_event_ex(input, TRUE, FALSE, code);
	freerdp_input_send_keyboard_event_ex(input, FALSE, FALSE, code);
}

/* Sends whatever the script has due; false once it is finished. */
static bool activity_due(rdpInput *input, uint64_t since_connect_us)
{
	const step *st;

	if (s_step >= ARRAYSIZE(s_steps)) {
		return false;
	}
	st = &s_steps[s_step];
	if (since_connect_us < (uint64_t)st->at_ms * 1000u) {
		return true;
	}
	if (s_char == 0 && s_activity != NULL) {
		fprintf(s_activity, "%" PRIu64 " %s\n", since_connect_us, st->what);
		fflush(s_activity);
	}
	switch (st->kind) {
	case STEP_CHORD:
		freerdp_input_send_keyboard_event_ex(input, TRUE, FALSE, st->modifier);
		key(input, st->key);
		freerdp_input_send_keyboard_event_ex(input, FALSE, FALSE, st->modifier);
		break;
	case STEP_KEY:
		if (st->key != 0) {
			key(input, st->key);
		}
		break;
	case STEP_TEXT:
		if (since_connect_us < s_next_char_us) {
			return true;
		}
		if (st->text[s_char] == '\n') {
			key(input, RDP_SCANCODE_RETURN);
		} else {
			freerdp_input_send_unicode_keyboard_event(input, 0, (UINT16)(unsigned char)st->text[s_char]);
			freerdp_input_send_unicode_keyboard_event(input, KBD_FLAGS_RELEASE,
				(UINT16)(unsigned char)st->text[s_char]);
		}
		s_next_char_us = since_connect_us + TYPE_MS * 1000u;
		if (st->text[++s_char] != '\0') {
			return true;
		}
		break;
	}
	s_char = 0;
	s_next_char_us = 0;
	s_step++;
	return true;
}

/* --- FreeRDP callbacks -------------------------------------------------------- */

static UINT capture_start_frame(RdpgfxClientContext *context, const RDPGFX_START_FRAME_PDU *start)
{
	s_frame_id = start->frameId;
	return s_gdi_start_frame(context, start);
}

static UINT capture_surface_command(RdpgfxClientContext *context, const RDPGFX_SURFACE_COMMAND *cmd)
{
	uint64_t t0 = now_us();
	UINT status = s_gdi_surface_command(context, cmd);
	uint64_t t1 = now_us();

	s_commands++;
	if (cmd->codecId < CODEC_SLOTS) {
		s_codec_counts[cmd->codecId]++;
	}
	write_raw(cmd, t0 - s_start_us, t1 - t0, status);
	if (cmd->codecId == RDPGFX_CODECID_AVC420) {
		s_avc420++;
		write_stream(cmd, t0 - s_start_us);
		if (status != CHANNEL_RC_OK) {
			s_decode_failed++;
			return CHANNEL_RC_OK;
		}
	}
	return status;
}

static void on_channel_connected(void *context, const ChannelConnectedEventArgs *e)
{
	/* FreeRDP's handler sets up the GDI's graphics pipeline callbacks; ours go round them. */
	freerdp_client_OnChannelConnectedEventHandler(context, e);
	if (strcmp(e->name, RDPGFX_DVC_CHANNEL_NAME) == 0) {
		s_gfx = (RdpgfxClientContext *)e->pInterface;
		s_gdi_surface_command = s_gfx->SurfaceCommand;
		s_gdi_start_frame = s_gfx->StartFrame;
		s_gfx->SurfaceCommand = capture_surface_command;
		s_gfx->StartFrame = capture_start_frame;
	}
}

static void on_channel_disconnected(void *context, const ChannelDisconnectedEventArgs *e)
{
	if (strcmp(e->name, RDPGFX_DVC_CHANNEL_NAME) == 0 && s_gfx != NULL) {
		s_gfx->SurfaceCommand = s_gdi_surface_command;
		s_gfx->StartFrame = s_gdi_start_frame;
		s_gfx = NULL;
	}
	freerdp_client_OnChannelDisconnectedEventHandler(context, e);
}

static BOOL capture_pre_connect(freerdp *instance)
{
	rdpContext *context = instance->context;

	s_start_us = now_us();
	return PubSub_SubscribeChannelConnected(context->pubSub, on_channel_connected) >= 0 &&
		PubSub_SubscribeChannelDisconnected(context->pubSub, on_channel_disconnected) >= 0;
}

static BOOL capture_desktop_resize(rdpContext *context)
{
	rdpSettings *settings = context->settings;

	return gdi_resize(context->gdi, freerdp_settings_get_uint32(settings, FreeRDP_DesktopWidth),
		freerdp_settings_get_uint32(settings, FreeRDP_DesktopHeight));
}

static BOOL capture_post_connect(freerdp *instance)
{
	if (!gdi_init(instance, PIXEL_FORMAT_XRGB32)) {
		return FALSE;
	}
	/* The graphics pipeline's Reset Graphics PDU resizes the desktop through this. */
	instance->context->update->DesktopResize = capture_desktop_resize;
	return TRUE;
}

static void capture_post_disconnect(freerdp *instance)
{
	PubSub_UnsubscribeChannelConnected(instance->context->pubSub, on_channel_connected);
	PubSub_UnsubscribeChannelDisconnected(instance->context->pubSub, on_channel_disconnected);
	gdi_free(instance);
}

static BOOL capture_client_new(freerdp *instance, rdpContext *context)
{
	(void)context;
	instance->PreConnect = capture_pre_connect;
	instance->PostConnect = capture_post_connect;
	instance->PostDisconnect = capture_post_disconnect;
	instance->GetAccessToken = client_failsafe_get_access_token;
	/* FreeRDP's terminal prompts for the password and the certificate. */
	instance->AuthenticateEx = client_cli_authenticate_ex;
	instance->VerifyCertificateEx = client_cli_verify_certificate_ex;
	instance->VerifyChangedCertificateEx = client_cli_verify_changed_certificate_ex;
	return TRUE;
}

static int run(freerdp *instance, uint64_t seconds, bool activity)
{
	HANDLE handles[MAXIMUM_WAIT_OBJECTS];
	uint64_t end_us;
	uint64_t connected_us;
	int result = 0;

	if (!freerdp_connect(instance)) {
		fprintf(stderr, "connection failed: 0x%08" PRIx32 "\n", freerdp_get_last_error(instance->context));
		return 1;
	}
	connected_us = now_us();
	if (activity) {
		seconds = ACTIVITY_SECONDS;
		printf("connected; capturing for %u s and acting as a user (Command Prompt, typing, scrolling, "
			"snapping the window); do not use the host meanwhile\n", ACTIVITY_SECONDS);
	} else if (seconds > 0) {
		printf("connected; capturing for %" PRIu64 " s\n", seconds);
	} else {
		printf("connected; capturing until the host ends the session\n");
	}
	end_us = seconds > 0 ? connected_us + seconds * 1000000u : 0;
	while (!freerdp_shall_disconnect_context(instance->context)) {
		DWORD count = freerdp_get_event_handles(instance->context, handles, ARRAYSIZE(handles));
		bool acting = activity && activity_due(instance->context->input, now_us() - s_start_us);

		if (count == 0 || WaitForMultipleObjects(count, handles, FALSE, acting ? 20 : 250) == WAIT_FAILED) {
			result = 1;
			break;
		}
		if (!freerdp_check_event_handles(instance->context)) {
			if (freerdp_get_last_error(instance->context) != FREERDP_ERROR_SUCCESS) {
				result = 1;
			}
			break;
		}
		if (end_us != 0 && now_us() >= end_us) {
			break;
		}
	}
	freerdp_disconnect(instance);
	return result;
}

static void usage(const char *program)
{
	fprintf(stderr,
		"usage: %s [--out DIR] [--seconds N] [--name NAME] [--no-activity] <FreeRDP options>\n"
		"  e.g. %s --out win-800x480 --name win800 /v:HOST /u:USER /cert:tofu /gfx:AVC420 /size:800x480 /bpp:32\n",
		program, program);
}

int main(int argc, char *argv[])
{
	RDP_CLIENT_ENTRY_POINTS entry;
	const char *out = "avc420-capture";
	uint64_t seconds = 0;
	bool activity = true;
	char path[700];
	char **rdp_argv;
	int rdp_argc = 1;
	rdpContext *context;
	FILE *summary;
	int result;

	/* Our options first; everything else is FreeRDP's command line. */
	rdp_argv = calloc((size_t)argc + 1, sizeof(char *));
	if (rdp_argv == NULL) {
		return 1;
	}
	rdp_argv[0] = argv[0];
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
			out = argv[++i];
		} else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
			seconds = strtoull(argv[++i], NULL, 10);
		} else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
			s_name = argv[++i];
		} else if (strcmp(argv[i], "--no-activity") == 0) {
			activity = false;
		} else if (strcmp(argv[i], "--help") == 0) {
			usage(argv[0]);
			return 0;
		} else {
			rdp_argv[rdp_argc++] = argv[i];
		}
	}
	if (rdp_argc == 1) {
		usage(argv[0]);
		return 1;
	}

	snprintf(s_dir, sizeof(s_dir), "%s", out);
	if (make_dir(s_dir) != 0) {
		fprintf(stderr, "cannot create %s: %s (it must not exist yet)\n", s_dir, strerror(errno));
		return 1;
	}
	snprintf(path, sizeof(path), "%s/raw", s_dir);
	make_dir(path);
	snprintf(path, sizeof(path), "%s/streams", s_dir);
	make_dir(path);
	if (activity) {
		snprintf(path, sizeof(path), "%s/activity.txt", s_dir);
		s_activity = fopen(path, "w");
		if (s_activity != NULL) {
			fprintf(s_activity, "# t_us (from connecting, as in the .idx files) step\n");
		}
	}

	memset(&entry, 0, sizeof(entry));
	entry.Version = RDP_CLIENT_INTERFACE_VERSION;
	entry.Size = sizeof(RDP_CLIENT_ENTRY_POINTS_V1);
	entry.ContextSize = sizeof(capture_context);
	entry.ClientNew = capture_client_new;

	context = freerdp_client_context_new(&entry);
	if (context == NULL) {
		return 1;
	}
	if (freerdp_client_settings_parse_command_line(context->settings, rdp_argc, rdp_argv, FALSE) != 0) {
		freerdp_client_settings_command_line_status_print(context->settings, -1, rdp_argc, rdp_argv);
		freerdp_client_context_free(context);
		return 1;
	}
	if (!freerdp_settings_get_bool(context->settings, FreeRDP_SupportGraphicsPipeline)) {
		fprintf(stderr, "the graphics pipeline is off: add /gfx:AVC420\n");
		freerdp_client_context_free(context);
		return 1;
	}
	freerdp_client_start(context);
	result = run(context->instance, seconds, activity);
	freerdp_client_stop(context);
	freerdp_client_context_free(context);

	for (int i = 0; i < s_segment_count; i++) {
		if (s_segments[i].open) {
			fclose(s_segments[i].h264);
			fclose(s_segments[i].idx);
		}
	}
	printf("written to %s: ", s_dir);
	write_summary(stdout);
	snprintf(path, sizeof(path), "%s/summary.txt", s_dir);
	summary = fopen(path, "w");
	if (summary != NULL) {
		write_summary(summary);
		fclose(summary);
	}
	if (s_activity != NULL) {
		fclose(s_activity);
	}
	free(rdp_argv);
	return result;
}
