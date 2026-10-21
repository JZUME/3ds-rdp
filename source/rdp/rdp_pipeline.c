/*
 * The graphics pipeline for the FreeRDP backend (T18). When the host opens
 * the rdpgfx dynamic channel, FreeRDP's GDI takes the pipeline's surfaces,
 * decodes their surface commands and copies each finished frame into the
 * GDI surface between BeginPaint and EndPaint, as a classic update would
 * be (rdp_graphics.c copies it on into the viewport). This file opens and
 * closes that, and measures it: the memory the decoders take, each codec's
 * decode time and the memory it keeps, the surfaces and the frames.
 *
 * Threads: the drdynvc channel runs synchronously
 * (FreeRDP_SynchronousDynamicChannels), so the channel events and every
 * pipeline callback run on the connection thread, inside
 * freerdp_check_event_handles(), like the classic updates. s_lock guards
 * s_stats, which rdp_pipeline_get() reads from any thread.
 */
#include <stdio.h>
#include <string.h>

/* <3ds.h> (through diag.h) must come before WinPR: see docs/winpr-3ds.md. */
#include "diag/diag.h"
#include "rdp_pipeline.h"

#include <winpr/synch.h>
#include <freerdp/channels/rdpgfx.h>
#include <freerdp/client/rdpgfx.h>
#include <freerdp/codecs.h>
#include <freerdp/event.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/gdi/gfx.h>
#include <freerdp/settings.h>

/* Failed surface commands logged one by one; later ones are only counted. */
#define ERRORS_LOGGED 8

static CRITICAL_SECTION s_lock;
static bool s_lock_ready;
static rdp_pipeline s_stats;
static rdp_pipeline s_logged; /* at the last periodic log line */
/* What one decoder context of each kind cost, measured once for each desktop size in a run. */
static u32 s_context_bytes[RDP_CODEC_COUNT];
static u32 s_context_width;
static u32 s_context_height;

/* FreeRDP's GDI callbacks, wrapped to measure them. Set while the channel is open. */
static pcRdpgfxStartFrame s_start_frame;
static pcRdpgfxEndFrame s_end_frame;
static pcRdpgfxSurfaceCommand s_surface_command;
static pcRdpgfxCreateSurface s_create_surface;
static pcRdpgfxDeleteSurface s_delete_surface;
static pcRdpgfxSolidFill s_solid_fill;
static pcRdpgfxSurfaceToSurface s_surface_to_surface;
static pcRdpgfxSurfaceToCache s_surface_to_cache;
static pcRdpgfxCacheToSurface s_cache_to_surface;
static u64 s_frame_start_us;
static bool s_in_frame;

static void lock(void)
{
	EnterCriticalSection(&s_lock);
}

static void unlock(void)
{
	LeaveCriticalSection(&s_lock);
}

const char *rdp_codec_name(rdp_codec codec)
{
	static const char *const names[RDP_CODEC_COUNT] = {
		[RDP_CODEC_UNCOMPRESSED] = "uncompressed",
		[RDP_CODEC_PROGRESSIVE] = "progressive",
		[RDP_CODEC_REMOTEFX] = "remotefx",
		[RDP_CODEC_PLANAR] = "planar",
		[RDP_CODEC_CLEARCODEC] = "clearcodec",
		[RDP_CODEC_ALPHA] = "alpha",
		[RDP_CODEC_AVC] = "avc",
		[RDP_CODEC_OTHER] = "other",
	};

	return codec < RDP_CODEC_COUNT ? names[codec] : "?";
}

static rdp_codec codec_of(UINT32 id)
{
	switch (id) {
	case RDPGFX_CODECID_UNCOMPRESSED:
		return RDP_CODEC_UNCOMPRESSED;
	case RDPGFX_CODECID_CAPROGRESSIVE:
	case RDPGFX_CODECID_CAPROGRESSIVE_V2:
		return RDP_CODEC_PROGRESSIVE;
	case RDPGFX_CODECID_CAVIDEO:
		return RDP_CODEC_REMOTEFX;
	case RDPGFX_CODECID_PLANAR:
		return RDP_CODEC_PLANAR;
	case RDPGFX_CODECID_CLEARCODEC:
		return RDP_CODEC_CLEARCODEC;
	case RDPGFX_CODECID_ALPHA:
		return RDP_CODEC_ALPHA;
	case RDPGFX_CODECID_AVC420:
	case RDPGFX_CODECID_AVC444:
	case RDPGFX_CODECID_AVC444v2:
		return RDP_CODEC_AVC;
	default:
		return RDP_CODEC_OTHER;
	}
}

void rdp_pipeline_reset(void)
{
	if (!s_lock_ready) {
		InitializeCriticalSection(&s_lock);
		s_lock_ready = true;
	}
	lock();
	memset(&s_stats, 0, sizeof(s_stats));
	unlock();
	memset(&s_logged, 0, sizeof(s_logged));
	s_in_frame = false;
}

void rdp_pipeline_get(rdp_pipeline *out)
{
	if (!s_lock_ready) {
		memset(out, 0, sizeof(*out));
		return;
	}
	lock();
	*out = s_stats;
	unlock();
}

static u32 heap_now(void)
{
	diag_mem mem;

	diag_mem_sample(&mem);
	return mem.heap_used;
}

/* Caller holds s_lock. */
static void note_heap(u32 heap)
{
	if (heap > s_stats.heap_peak) {
		s_stats.heap_peak = heap;
	}
}

static void time_add(rdp_timing *timing, u64 us)
{
	u32 value = us > UINT32_MAX ? UINT32_MAX : (u32)us;

	timing->count++;
	timing->total_us += value;
	if (value > timing->max_us) {
		timing->max_us = value;
	}
}

/* --- Wrapped GDI callbacks ----------------------------------------------- */

static UINT pipe_start_frame(RdpgfxClientContext *gfx, const RDPGFX_START_FRAME_PDU *start)
{
	s_frame_start_us = diag_now_us();
	s_in_frame = true;
	return s_start_frame(gfx, start);
}

/* FreeRDP's EndFrame copies the frame's surfaces to the GDI surface: one paint (rdp_graphics.c). */
static UINT pipe_end_frame(RdpgfxClientContext *gfx, const RDPGFX_END_FRAME_PDU *end)
{
	UINT rc = s_end_frame(gfx, end);
	u64 us = s_in_frame ? diag_now_us() - s_frame_start_us : 0;
	u32 heap = heap_now();
	bool first;

	lock();
	first = s_stats.frames == 0;
	s_stats.frames++;
	if (s_in_frame) {
		time_add(&s_stats.frame, us);
	}
	note_heap(heap);
	unlock();
	s_in_frame = false;

	if (first) {
		diag_logf("rdp pipe: first frame %lu us, heap %luK", (unsigned long)us, (unsigned long)(heap / 1024));
	}
	return rc;
}

/*
 * Planar and ClearCodec are set up at their first command (slim_decoders()),
 * at the desktop size, which is what a Reset Graphics resizes them to.
 */
static void prepare_decoder(RdpgfxClientContext *gfx, rdp_codec codec)
{
	const rdpGdi *gdi = gfx->custom;
	UINT32 flag;
	u32 before;
	u32 after;

	if (codec == RDP_CODEC_PLANAR && gfx->codecs->planar == NULL) {
		flag = FREERDP_CODEC_PLANAR;
	} else if (codec == RDP_CODEC_CLEARCODEC && gfx->codecs->clear == NULL) {
		flag = FREERDP_CODEC_CLEARCODEC;
	} else {
		return;
	}
	before = heap_now();
	if (gdi == NULL || !freerdp_client_codecs_prepare(gfx->codecs, flag, (UINT32)gdi->width, (UINT32)gdi->height)) {
		diag_logf("rdp pipe: %s decoder not set up", rdp_codec_name(codec));
		return;
	}
	after = heap_now();
	diag_logf("rdp pipe: %s decoder set up for its first command, %luK", rdp_codec_name(codec),
		(unsigned long)((after > before ? after - before : 0) / 1024));
}

/*
 * One surface command decoded into its surface. The heap before and after
 * says what the decoder kept: a progressive surface keeps about 75 KiB for
 * each tile it has received, for example.
 */
static UINT pipe_surface_command(RdpgfxClientContext *gfx, const RDPGFX_SURFACE_COMMAND *cmd)
{
	rdp_codec codec = codec_of(cmd->codecId);
	rdp_codec_stats *stats = &s_stats.codec[codec];
	u32 before;
	u32 after;
	u64 start;
	u64 us;
	UINT rc;
	bool first;
	bool log_error;

	if (gfx->codecs != NULL) {
		prepare_decoder(gfx, codec);
	}
	before = heap_now();
	start = diag_now_us();
	rc = s_surface_command(gfx, cmd);
	us = diag_now_us() - start;
	after = heap_now();

	lock();
	first = stats->commands == 0;
	stats->commands++;
	stats->bytes += cmd->length;
	time_add(&stats->decode, us);
	if (after > before) {
		stats->heap_kept += after - before;
	}
	log_error = rc != CHANNEL_RC_OK && stats->errors++ < ERRORS_LOGGED;
	note_heap(after);
	unlock();

	if (first) {
		diag_logf("rdp pipe: first %s command (codec 0x%04lX) on surface %lu: %lu bytes, %lu us, heap +%ldK",
			rdp_codec_name(codec), (unsigned long)cmd->codecId, (unsigned long)cmd->surfaceId,
			(unsigned long)cmd->length, (unsigned long)us, ((long)after - (long)before) / 1024);
	}
	if (log_error) {
		diag_logf("rdp pipe: %s command on surface %lu not decoded (0x%08lX)", rdp_codec_name(codec),
			(unsigned long)cmd->surfaceId, (unsigned long)rc);
	}
	return rc;
}

static u32 surface_bytes(RdpgfxClientContext *gfx, UINT16 id)
{
	const gdiGfxSurface *surface = gfx->GetSurfaceData != NULL ? gfx->GetSurfaceData(gfx, id) : NULL;

	return surface != NULL ? surface->scanline * surface->height : 0;
}

static UINT pipe_create_surface(RdpgfxClientContext *gfx, const RDPGFX_CREATE_SURFACE_PDU *create)
{
	UINT rc = s_create_surface(gfx, create);
	u32 bytes = rc == CHANNEL_RC_OK ? surface_bytes(gfx, create->surfaceId) : 0;
	u32 heap = heap_now();

	lock();
	if (rc == CHANNEL_RC_OK) {
		s_stats.surfaces++;
		s_stats.surface_bytes += bytes;
		if (s_stats.surface_bytes > s_stats.surface_bytes_peak) {
			s_stats.surface_bytes_peak = s_stats.surface_bytes;
		}
	}
	note_heap(heap);
	unlock();

	diag_logf("rdp pipe: surface %u %ux%u %s: %luK%s, heap %luK", create->surfaceId, create->width, create->height,
		create->pixelFormat == GFX_PIXEL_FORMAT_ARGB_8888 ? "ARGB" : "XRGB", (unsigned long)(bytes / 1024),
		rc == CHANNEL_RC_OK ? "" : " NOT CREATED", (unsigned long)(heap / 1024));
	return rc;
}

static UINT pipe_delete_surface(RdpgfxClientContext *gfx, const RDPGFX_DELETE_SURFACE_PDU *del)
{
	u32 bytes = surface_bytes(gfx, del->surfaceId);
	UINT rc = s_delete_surface(gfx, del);

	lock();
	if (bytes != 0 && s_stats.surfaces > 0) {
		s_stats.surfaces--;
		s_stats.surface_bytes -= bytes <= s_stats.surface_bytes ? bytes : s_stats.surface_bytes;
	}
	unlock();
	return rc;
}

static UINT pipe_solid_fill(RdpgfxClientContext *gfx, const RDPGFX_SOLID_FILL_PDU *fill)
{
	lock();
	s_stats.fills++;
	unlock();
	return s_solid_fill(gfx, fill);
}

static UINT pipe_surface_to_surface(RdpgfxClientContext *gfx, const RDPGFX_SURFACE_TO_SURFACE_PDU *copy)
{
	lock();
	s_stats.surface_copies++;
	unlock();
	return s_surface_to_surface(gfx, copy);
}

static UINT pipe_surface_to_cache(RdpgfxClientContext *gfx, const RDPGFX_SURFACE_TO_CACHE_PDU *copy)
{
	lock();
	s_stats.cache_copies++;
	unlock();
	return s_surface_to_cache(gfx, copy);
}

static UINT pipe_cache_to_surface(RdpgfxClientContext *gfx, const RDPGFX_CACHE_TO_SURFACE_PDU *copy)
{
	lock();
	s_stats.cache_copies++;
	unlock();
	return s_cache_to_surface(gfx, copy);
}

/* --- Channel ------------------------------------------------------------- */

/*
 * What one decoder context of each kind costs at this desktop size, set up
 * on its own and freed again, once for each size in a run. The pipeline's
 * own set is made in one go by gdi_graphics_pipeline_init(), so it cannot
 * be split there.
 */
static void measure_contexts(const rdpSettings *settings)
{
	static const struct {
		UINT32 flag;
		rdp_codec codec;
	} decoders[] = {
		{ FREERDP_CODEC_PROGRESSIVE, RDP_CODEC_PROGRESSIVE },
		{ FREERDP_CODEC_REMOTEFX, RDP_CODEC_REMOTEFX },
		{ FREERDP_CODEC_PLANAR, RDP_CODEC_PLANAR },
		{ FREERDP_CODEC_CLEARCODEC, RDP_CODEC_CLEARCODEC },
	};
	UINT32 width = freerdp_settings_get_uint32(settings, FreeRDP_DesktopWidth);
	UINT32 height = freerdp_settings_get_uint32(settings, FreeRDP_DesktopHeight);
	rdpCodecs *codecs = NULL;

	if (width != s_context_width || height != s_context_height) {
		codecs = freerdp_client_codecs_new(freerdp_settings_get_uint32(settings, FreeRDP_ThreadingFlags));
	}
	if (codecs != NULL) {
		memset(s_context_bytes, 0, sizeof(s_context_bytes));
		for (size_t i = 0; i < sizeof(decoders) / sizeof(decoders[0]); i++) {
			u32 before = heap_now();

			if (freerdp_client_codecs_prepare(codecs, decoders[i].flag, width, height)) {
				u32 after = heap_now();

				s_context_bytes[decoders[i].codec] = after > before ? after - before : 0;
			}
		}
		freerdp_client_codecs_free(codecs);
		s_context_width = width;
		s_context_height = height;
		diag_logf("rdp pipe: one decoder context at %lux%lu: progressive %luK, remotefx %luK, planar %luK, "
			  "clearcodec %luK",
			(unsigned long)width, (unsigned long)height,
			(unsigned long)(s_context_bytes[RDP_CODEC_PROGRESSIVE] / 1024),
			(unsigned long)(s_context_bytes[RDP_CODEC_REMOTEFX] / 1024),
			(unsigned long)(s_context_bytes[RDP_CODEC_PLANAR] / 1024),
			(unsigned long)(s_context_bytes[RDP_CODEC_CLEARCODEC] / 1024));
	}

	lock();
	memcpy(s_stats.context_bytes, s_context_bytes, sizeof(s_context_bytes));
	unlock();
}

/*
 * gdi_graphics_pipeline_init() sets up every decoder at the desktop size,
 * and planar alone takes about 17 bytes a pixel. Keep RemoteFX progressive
 * (what GNOME sends) and RemoteFX; planar and ClearCodec are set up at
 * their first command (prepare_decoder()). This runs before the host can
 * create a surface, as each surface keeps a pointer to the set. Not fatal:
 * the full set stays if this fails.
 */
static void slim_decoders(const rdpSettings *settings, RdpgfxClientContext *gfx)
{
	rdpCodecs *codecs = freerdp_client_codecs_new(freerdp_settings_get_uint32(settings, FreeRDP_ThreadingFlags));

	if (codecs == NULL ||
		!freerdp_client_codecs_prepare(codecs, FREERDP_CODEC_PROGRESSIVE | FREERDP_CODEC_REMOTEFX | FREERDP_CODEC_ALPHACODEC,
			freerdp_settings_get_uint32(settings, FreeRDP_DesktopWidth),
			freerdp_settings_get_uint32(settings, FreeRDP_DesktopHeight))) {
		freerdp_client_codecs_free(codecs);
		diag_logf("rdp pipe: every decoder kept");
		return;
	}
	freerdp_client_codecs_free(gfx->codecs);
	gfx->codecs = codecs;
}

/* Never wrap the wrapper: a channel opened again after a redirection gets the GDI's callbacks afresh. */
#define WRAP(field, saved, wrapper)          \
	do {                                     \
		if (gfx->field != (wrapper)) {       \
			saved = gfx->field;              \
			gfx->field = (wrapper);          \
		}                                    \
	} while (0)

static void open_pipeline(rdpContext *context, RdpgfxClientContext *gfx)
{
	u32 before;
	u32 after;

	if (context->gdi == NULL) {
		diag_logf("rdp pipe: rdpgfx opened before the GDI surface; not used");
		return;
	}
	measure_contexts(context->settings);

	before = heap_now();
	if (!gdi_graphics_pipeline_init(context->gdi, gfx)) {
		diag_logf("rdp pipe: rdpgfx opened, decoders NOT set up (heap %luK)", (unsigned long)(heap_now() / 1024));
		return;
	}
	slim_decoders(context->settings, gfx);
	after = heap_now();

	WRAP(StartFrame, s_start_frame, pipe_start_frame);
	WRAP(EndFrame, s_end_frame, pipe_end_frame);
	WRAP(SurfaceCommand, s_surface_command, pipe_surface_command);
	WRAP(CreateSurface, s_create_surface, pipe_create_surface);
	WRAP(DeleteSurface, s_delete_surface, pipe_delete_surface);
	WRAP(SolidFill, s_solid_fill, pipe_solid_fill);
	WRAP(SurfaceToSurface, s_surface_to_surface, pipe_surface_to_surface);
	WRAP(SurfaceToCache, s_surface_to_cache, pipe_surface_to_cache);
	WRAP(CacheToSurface, s_cache_to_surface, pipe_cache_to_surface);

	lock();
	s_stats.open = true;
	s_stats.opens++;
	s_stats.heap_open = before;
	s_stats.heap_decoders = after > before ? after - before : 0;
	note_heap(after);
	unlock();

	diag_logf("rdp pipe: rdpgfx open, decoders %luK (planar and clearcodec at first use), heap %luK; AVC not offered",
		(unsigned long)((after > before ? after - before : 0) / 1024), (unsigned long)(after / 1024));
}

#undef WRAP

static void rdp_channel_connected(void *context, const ChannelConnectedEventArgs *e)
{
	if (strcmp(e->name, RDPGFX_DVC_CHANNEL_NAME) == 0) {
		open_pipeline(context, (RdpgfxClientContext *)e->pInterface);
	}
}

static void rdp_channel_disconnected(void *context, const ChannelDisconnectedEventArgs *e)
{
	rdpContext *rdp_context = context;
	bool was_open;

	if (strcmp(e->name, RDPGFX_DVC_CHANNEL_NAME) != 0) {
		return;
	}
	lock();
	was_open = s_stats.open;
	s_stats.open = false;
	s_stats.surfaces = 0;
	s_stats.surface_bytes = 0;
	unlock();
	if (was_open) {
		gdi_graphics_pipeline_uninit(rdp_context->gdi, (RdpgfxClientContext *)e->pInterface);
		diag_logf("rdp pipe: rdpgfx closed, heap %luK", (unsigned long)(heap_now() / 1024));
	}
}

bool rdp_pipeline_subscribe(rdpContext *context)
{
	return PubSub_SubscribeChannelConnected(context->pubSub, rdp_channel_connected) >= 0 &&
		PubSub_SubscribeChannelDisconnected(context->pubSub, rdp_channel_disconnected) >= 0;
}

void rdp_pipeline_unsubscribe(rdpContext *context)
{
	if (PubSub_UnsubscribeChannelConnected(context->pubSub, rdp_channel_connected) < 0 ||
		PubSub_UnsubscribeChannelDisconnected(context->pubSub, rdp_channel_disconnected) < 0) {
		diag_logf("rdp pipe: channel event unsubscribe failed");
	}
}

/* --- Log ----------------------------------------------------------------- */

static u32 ms_of(u64 us)
{
	return (u32)((us + 500) / 1000);
}

static void log_codec(rdp_codec codec, const rdp_codec_stats *c, u32 context_bytes)
{
	diag_logf("rdp pipe codec %-12s %5lu cmd, %5lu KB in, decode mean %5lu us max %6lu us, total %6lu ms; "
		  "kept %luK, context %luK; %lu not decoded",
		rdp_codec_name(codec), (unsigned long)c->commands, (unsigned long)(c->bytes / 1024),
		(unsigned long)(c->commands ? c->decode.total_us / c->commands : 0), (unsigned long)c->decode.max_us,
		(unsigned long)ms_of(c->decode.total_us), (unsigned long)(c->heap_kept / 1024),
		(unsigned long)(context_bytes / 1024), (unsigned long)c->errors);
}

void rdp_pipeline_log(bool final)
{
	rdp_pipeline st;
	u32 frames;
	u64 frame_us;
	u64 decode_us = 0;
	u32 commands = 0;

	rdp_pipeline_get(&st);
	if (st.opens == 0) {
		return;
	}
	frames = st.frames - s_logged.frames;
	frame_us = st.frame.total_us - s_logged.frame.total_us;
	for (int c = 0; c < RDP_CODEC_COUNT; c++) {
		decode_us += st.codec[c].decode.total_us - s_logged.codec[c].decode.total_us;
		commands += st.codec[c].commands - s_logged.codec[c].commands;
	}
	s_logged = st;

	if (!final) {
		if (frames != 0) {
			diag_logf("rdp pipe: %lu frames, mean %lu us; %lu commands, decode %lu ms; surfaces %luK; heap peak %luK",
				(unsigned long)frames, (unsigned long)(frame_us / frames), (unsigned long)commands,
				(unsigned long)ms_of(decode_us), (unsigned long)(st.surface_bytes / 1024),
				(unsigned long)(st.heap_peak / 1024));
		}
		return;
	}

	diag_logf("rdp pipe: opened %lu time(s); heap at open %luK, decoders %luK, peak %luK; surfaces peak %luK",
		(unsigned long)st.opens, (unsigned long)(st.heap_open / 1024), (unsigned long)(st.heap_decoders / 1024),
		(unsigned long)(st.heap_peak / 1024), (unsigned long)(st.surface_bytes_peak / 1024));
	diag_logf("rdp pipe: %lu frames, mean %lu us, max %lu us; %lu solid fills, %lu surface copies, %lu cache copies",
		(unsigned long)st.frames, (unsigned long)(st.frames ? st.frame.total_us / st.frames : 0),
		(unsigned long)st.frame.max_us, (unsigned long)st.fills, (unsigned long)st.surface_copies,
		(unsigned long)st.cache_copies);
	for (int c = 0; c < RDP_CODEC_COUNT; c++) {
		if (st.codec[c].commands != 0 || st.context_bytes[c] != 0) {
			log_codec((rdp_codec)c, &st.codec[c], st.context_bytes[c]);
		}
	}
}
