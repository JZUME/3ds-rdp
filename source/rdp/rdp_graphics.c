/*
 * Classic graphics for the FreeRDP backend (T07, T08, T09): the capabilities
 * the client advertises, the GDI surface, the 400 x 240 viewport (the surface
 * scaled down to fit if it is larger) and the tiles of it that changed,
 * pointer shapes, update counts, the bitmap cache trace, BMP snapshots, and
 * the timings of each step.
 *
 * Threads: rdp_graphics_reset() runs on the main thread before a connection
 * starts. rdp_graphics_get(), rdp_request_snapshot(), the viewport, cursor
 * and pointer position readers and rdp_graphics_input_dropped() may run on
 * any thread. Everything else, including every FreeRDP callback, runs on
 * the connection thread, which alone touches the surface. s_lock guards
 * s_status, the snapshot request, the viewport and its changed region, and
 * the pointer shape and position the main thread reads.
 */
#include <stdio.h>
#include <string.h>

/* <3ds.h> (through diag.h) must come before WinPR: see docs/winpr-3ds.md. */
#include "diag/diag.h"
#include "rdp_graphics.h"

#include <winpr/synch.h>
#include <freerdp/codec/color.h>
#include <freerdp/codecs.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/graphics.h>
#include <freerdp/settings.h>
#include <freerdp/update.h>

/* Cached pointer shapes; the host may lower it. Windows asks for 25. */
#define RDP_POINTER_CACHE 25

#define SNAPSHOT_DESKTOP DIAG_DIR "/desktop.bmp"
#define SNAPSHOT_VIEWPORT DIAG_DIR "/viewport.bmp"
#define SNAPSHOT_POINTER DIAG_DIR "/pointer.bmp"

/* How often the connection thread logs its profile during a session. */
#define PERF_LOG_MS 10000

/* A latency probe with no viewport update for this long is given up. */
#define MARKER_TIMEOUT_US 3000000

/*
 * Bitmap cache trace (T09): a direct-mapped table of the hashes of recent
 * bitmap rectangles, about as many entries as the first two bitmap cache
 * cells FreeRDP offers by default (600 each). A power of two.
 */
#define BITMAP_TRACE_SLOTS 1024

/* Update counters looked up by name once per session: the indices are FreeRDP's. */
#define STATS_SET_MAX 64

typedef struct {
	size_t index[STATS_SET_MAX];
	size_t count;
} stats_set;

static CRITICAL_SECTION s_lock;
static bool s_lock_ready;
static rdp_graphics s_status;
static bool s_snapshot_requested;
static u64 s_active_ms;

static stats_set s_primary;
static stats_set s_secondary;
static stats_set s_surface;
static stats_set s_bitmap;

/*
 * The surface as the top screen shows it, RGB565 like the 3DS framebuffer:
 * one to one if it fits, otherwise scaled down to fit and centred.
 */
static u16 s_viewport[RDP_VIEWPORT_WIDTH * RDP_VIEWPORT_HEIGHT];

/*
 * Fit (T08): output column x of the scaled desktop averages surface columns
 * s_cols[x] to s_cols[x + 1] - 1, rows likewise; a box filter over whole
 * pixels, so a 1.5x scale alternates 1 and 2 pixel spans. s_recip[n] is
 * 65536 / n for averaging n pixels without a division (the ARM11 has no
 * divide instruction).
 */
#define RECIP_MAX 256
static bool s_scaled;
static u16 s_scale_w;   /* surface size the tables are for */
static u16 s_scale_h;
static u16 s_out_x;     /* the scaled desktop in the viewport */
static u16 s_out_y;
static u16 s_out_w;
static u16 s_out_h;
static u16 s_cols[RDP_VIEWPORT_WIDTH + 1];
static u16 s_rows[RDP_VIEWPORT_HEIGHT + 1];
static u32 s_recip[RECIP_MAX];
/* The tiles that changed since the main thread last took the viewport (T09). */
static rdp_region s_changed;

/* The current pointer shape, decoded to BGRA32. Zero size when hidden or the system default. */
static u32 s_pointer[RDP_POINTER_MAX * RDP_POINTER_MAX];
static u32 s_pointer_width;
static u32 s_pointer_height;
static u32 s_pointer_hot_x;
static u32 s_pointer_hot_y;
static rdp_cursor_kind s_pointer_kind;
static u32 s_pointer_generation;
static u16 s_position_x;
static u16 s_position_y;
static u32 s_position_generation;

/* Profile (T08): the current update, and the figures at the last periodic log line. */
static u64 s_paint_start_us;
static bool s_in_paint;
static u64 s_convert_us;
static rdp_perf s_perf_logged;
static u32 s_frames_logged;
static u64 s_perf_log_ms;

/* Bitmap cache trace (T09); connection thread only, the counts are in s_status. */
static pBitmapUpdate s_gdi_bitmap_update;
static u32 s_bitmap_seen[BITMAP_TRACE_SLOTS];

static u32 since(u64 start)
{
	return (u32)(diag_now_ms() - start);
}

static void lock(void)
{
	EnterCriticalSection(&s_lock);
}

static void unlock(void)
{
	LeaveCriticalSection(&s_lock);
}

void rdp_graphics_reset(void)
{
	if (!s_lock_ready) {
		InitializeCriticalSection(&s_lock);
		s_lock_ready = true;
	}

	lock();
	memset(&s_status, 0, sizeof(s_status));
	s_snapshot_requested = false;
	memset(s_viewport, 0, sizeof(s_viewport));
	rdp_region_clear(&s_changed);
	s_pointer_width = 0;
	s_pointer_height = 0;
	s_pointer_kind = RDP_CURSOR_DEFAULT;
	/* The view starts each session at generation 0: a new shape, but no host-set position. */
	s_pointer_generation++;
	s_position_generation = 0;
	unlock();

	s_in_paint = false;
	memset(&s_perf_logged, 0, sizeof(s_perf_logged));
	s_frames_logged = 0;
}

void rdp_graphics_get(rdp_graphics *out)
{
	if (!s_lock_ready) {
		memset(out, 0, sizeof(*out));
		return;
	}

	lock();
	*out = s_status;
	if (s_status.active) {
		out->perf.session_ms = since(s_active_ms);
	}
	unlock();
}

void rdp_request_snapshot(void)
{
	if (!s_lock_ready) {
		return;
	}

	lock();
	if (s_status.active) {
		s_snapshot_requested = true;
		s_status.snapshot_pending = true;
	}
	unlock();
}

/* --- Advertised capabilities --------------------------------------------- */

/*
 * Drawing orders the client accepts: the ones FreeRDP's GDI paints without
 * a bitmap, glyph or offscreen cache. FreeRDP rejects any other order the
 * host sends, so this list is also what the session can receive.
 */
static const struct {
	BYTE index;
	const char *name;
} s_orders[] = {
	{ NEG_DSTBLT_INDEX, "DstBlt" },
	{ NEG_PATBLT_INDEX, "PatBlt" },
	{ NEG_SCRBLT_INDEX, "ScrBlt" },
	{ NEG_OPAQUE_RECT_INDEX, "OpaqueRect" },
	{ NEG_MULTIOPAQUERECT_INDEX, "MultiOpaqueRect" },
	{ NEG_LINETO_INDEX, "LineTo" },
	{ NEG_POLYLINE_INDEX, "Polyline" },
};

/*
 * Capabilities only the client may lower. FreeRDP overwrites some of them
 * with the host's values when it reads the Demand Active (the large pointer
 * flags in 3.32.2), so rdp_graphics_confirm_active() sets them again before
 * the Confirm Active is written.
 */
static const struct {
	FreeRDP_Settings_Keys_Bool key;
	BOOL value;
} s_client_bools[] = {
	/* No caches the orders above do not need (each costs memory on the 3DS). */
	{ FreeRDP_BitmapCacheEnabled, FALSE },
	{ FreeRDP_BitmapCacheV3Enabled, FALSE },
	{ FreeRDP_BitmapCachePersistEnabled, FALSE },
};

static const struct {
	FreeRDP_Settings_Keys_UInt32 key;
	UINT32 value;
} s_client_uints[] = {
	/* The client's surface commands capability: no surface bits of any kind. */
	{ FreeRDP_SurfaceCommandsSupported, 0 },
	{ FreeRDP_GlyphSupportLevel, GLYPH_SUPPORT_NONE },
	{ FreeRDP_OffscreenSupportLevel, 0 },
	/* No large pointer capability: shapes up to 96 x 96, so one bounded buffer holds any of them. */
	{ FreeRDP_LargePointerFlag, 0 },
};

static bool apply_client_caps(rdpSettings *settings)
{
	for (size_t i = 0; i < sizeof(s_client_bools) / sizeof(s_client_bools[0]); i++) {
		if (!freerdp_settings_set_bool(settings, s_client_bools[i].key, s_client_bools[i].value)) {
			return false;
		}
	}
	for (size_t i = 0; i < sizeof(s_client_uints) / sizeof(s_client_uints[0]); i++) {
		if (!freerdp_settings_set_uint32(settings, s_client_uints[i].key, s_client_uints[i].value)) {
			return false;
		}
	}
	return true;
}

bool rdp_graphics_settings(rdpSettings *settings, u16 width, u16 height)
{
	static const struct {
		FreeRDP_Settings_Keys_Bool key;
		BOOL value;
	} bools[] = {
		/* No graphics pipeline and no codecs: classic bitmap updates and orders only. */
		{ FreeRDP_SupportGraphicsPipeline, FALSE },
		{ FreeRDP_RemoteFxCodec, FALSE },
		{ FreeRDP_NSCodec, FALSE },
		{ FreeRDP_GfxH264, FALSE },
		{ FreeRDP_GfxAVC444, FALSE },
		{ FreeRDP_SurfaceFrameMarkerEnabled, FALSE },
		/* An order the client did not advertise ends the session instead of being painted. */
		{ FreeRDP_AllowUnanouncedOrdersFromServer, FALSE },
		/* A host that changes the size on reactivation is followed (rdp_desktop_resize). */
		{ FreeRDP_DesktopResize, TRUE },
	};
	static const struct {
		FreeRDP_Settings_Keys_UInt32 key;
		UINT32 value;
	} uints[] = {
		{ FreeRDP_PointerCacheSize, RDP_POINTER_CACHE },
		{ FreeRDP_ColorPointerCacheSize, RDP_POINTER_CACHE },
		{ FreeRDP_ColorDepth, 16 },
	};
	BYTE *order_support = freerdp_settings_get_pointer_writable(settings, FreeRDP_OrderSupport);
	char names[96];
	size_t used = 0;

	for (size_t i = 0; i < sizeof(bools) / sizeof(bools[0]); i++) {
		if (!freerdp_settings_set_bool(settings, bools[i].key, bools[i].value)) {
			return false;
		}
	}
	for (size_t i = 0; i < sizeof(uints) / sizeof(uints[0]); i++) {
		if (!freerdp_settings_set_uint32(settings, uints[i].key, uints[i].value)) {
			return false;
		}
	}
	if (!apply_client_caps(settings) || order_support == NULL ||
		!freerdp_settings_set_uint32(settings, FreeRDP_DesktopWidth, width) ||
		!freerdp_settings_set_uint32(settings, FreeRDP_DesktopHeight, height)) {
		return false;
	}

	/* Replaces FreeRDP's defaults, which today are the same list. The host can only remove orders. */
	memset(order_support, 0, 32);
	names[0] = '\0';
	for (size_t i = 0; i < sizeof(s_orders) / sizeof(s_orders[0]); i++) {
		int n = snprintf(names + used, sizeof(names) - used, "%s%s", i ? " " : "", s_orders[i].name);

		order_support[s_orders[i].index] = 1;
		used = (n < 0 || (size_t)n >= sizeof(names) - used) ? sizeof(names) - 1 : used + (size_t)n;
	}

	diag_logf("rdp gfx: ask %ux%u 16 bpp, bitmap updates, orders %s", width, height, names);
	diag_logf("rdp gfx: no surface commands, codecs, GFX, glyph/bitmap/offscreen cache; pointers <= %dx%d",
		RDP_POINTER_MAX, RDP_POINTER_MAX);
	return true;
}

void rdp_graphics_confirm_active(rdpSettings *settings)
{
	for (size_t i = 0; i < sizeof(s_client_bools) / sizeof(s_client_bools[0]); i++) {
		if (freerdp_settings_get_bool(settings, s_client_bools[i].key) != s_client_bools[i].value) {
			diag_logf("rdp gfx: %s taken from the host, set back",
				freerdp_settings_get_name_for_key(s_client_bools[i].key));
		}
	}
	for (size_t i = 0; i < sizeof(s_client_uints) / sizeof(s_client_uints[0]); i++) {
		UINT32 value = freerdp_settings_get_uint32(settings, s_client_uints[i].key);

		if (value != s_client_uints[i].value) {
			diag_logf("rdp gfx: %s 0x%lX taken from the host, set back to 0x%lX",
				freerdp_settings_get_name_for_key(s_client_uints[i].key), (unsigned long)value,
				(unsigned long)s_client_uints[i].value);
		}
	}
	if (!apply_client_caps(settings)) {
		diag_logf("rdp gfx: client capabilities not set before Confirm Active");
	}
}

/* --- Update counts ------------------------------------------------------- */

static void stats_add(stats_set *set, size_t index)
{
	if (set->count < STATS_SET_MAX) {
		set->index[set->count++] = index;
	}
}

/* FreeRDP names its counters ("RDP_STATS_ORDER_PRIMARY [0x0a] OpaqueRect"); the layout is private. */
static void stats_resolve(void)
{
	memset(&s_primary, 0, sizeof(s_primary));
	memset(&s_secondary, 0, sizeof(s_secondary));
	memset(&s_surface, 0, sizeof(s_surface));
	memset(&s_bitmap, 0, sizeof(s_bitmap));

	for (size_t i = 0; i < rdp_stats_max_index(); i++) {
		const char *name = rdp_stats_name_for_index(i);

		if (strstr(name, "UNKNOWN") != NULL) {
			continue;
		}
		if (strncmp(name, "RDP_STATS_ORDER_PRIMARY ", 24) == 0) {
			stats_add(&s_primary, i);
		} else if (strncmp(name, "RDP_STATS_ORDER_SECONDARY ", 26) == 0) {
			stats_add(&s_secondary, i);
		} else if (strcmp(name, "RDP_STATS_SURFACE_BITS") == 0 || strcmp(name, "RDP_STATS_SURFACE_COMMAND") == 0) {
			stats_add(&s_surface, i);
		} else if (strcmp(name, "RDP_STATS_BITMAP_UPDATE") == 0) {
			stats_add(&s_bitmap, i);
		}
	}
}

static u32 stats_sum(rdpUpdate *update, const stats_set *set)
{
	uint64_t sum = 0;

	for (size_t i = 0; i < set->count; i++) {
		sum += rdp_stats_value_for_index(update, set->index[i]);
	}
	return sum > UINT32_MAX ? UINT32_MAX : (u32)sum;
}

/* Caller holds s_lock. */
static void stats_update(rdpUpdate *update)
{
	s_status.bitmap_updates = stats_sum(update, &s_bitmap);
	s_status.orders = stats_sum(update, &s_primary);
	s_status.cache_orders = stats_sum(update, &s_secondary);
	s_status.surface_bits = stats_sum(update, &s_surface);
}

/* Every counter FreeRDP kept for this session that is not zero: the update types received. */
static void log_update_types(rdpUpdate *update)
{
	for (size_t i = 0; i < rdp_stats_max_index(); i++) {
		uint64_t value = rdp_stats_value_for_index(update, i);

		if (value != 0) {
			diag_logf("rdp updates %s: %llu", rdp_stats_name_for_index(i), (unsigned long long)value);
		}
	}
}

/* --- Surface and viewport ------------------------------------------------ */

static bool surface_ready(const rdpGdi *gdi)
{
	return gdi != NULL && gdi->primary_buffer != NULL && gdi->width > 0 && gdi->height > 0 &&
		FreeRDPGetBytesPerPixel(gdi->dstFormat) == sizeof(u16);
}

static void add_changed(INT32 x0, INT32 y0, INT32 x1, INT32 y1)
{
	rdp_region_add(&s_changed, x0, y0, x1, y1);
}

/*
 * Lay the surface out in the viewport: one to one at the top left if it
 * fits, otherwise scaled down by the same factor both ways until it fits,
 * and centred. Caller holds s_lock; the viewport is cleared, and the caller
 * repaints it whole.
 */
static void setup_view(const rdpGdi *gdi)
{
	u32 w = (u32)gdi->width;
	u32 h = (u32)gdi->height;

	s_scale_w = (u16)w;
	s_scale_h = (u16)h;
	s_scaled = w > RDP_VIEWPORT_WIDTH || h > RDP_VIEWPORT_HEIGHT;
	if (!s_scaled) {
		s_out_w = (u16)w;
		s_out_h = (u16)h;
	} else if (w * RDP_VIEWPORT_HEIGHT >= h * RDP_VIEWPORT_WIDTH) {
		s_out_w = RDP_VIEWPORT_WIDTH;
		s_out_h = (u16)((h * RDP_VIEWPORT_WIDTH + w / 2) / w);
	} else {
		s_out_h = RDP_VIEWPORT_HEIGHT;
		s_out_w = (u16)((w * RDP_VIEWPORT_HEIGHT + h / 2) / h);
	}
	s_out_w = s_out_w ? s_out_w : 1;
	s_out_h = s_out_h ? s_out_h : 1;
	s_out_x = s_scaled ? (u16)((RDP_VIEWPORT_WIDTH - s_out_w) / 2) : 0;
	s_out_y = s_scaled ? (u16)((RDP_VIEWPORT_HEIGHT - s_out_h) / 2) : 0;

	for (u32 x = 0; x <= s_out_w; x++) {
		s_cols[x] = (u16)(x * w / s_out_w);
	}
	for (u32 y = 0; y <= s_out_h; y++) {
		s_rows[y] = (u16)(y * h / s_out_h);
	}
	for (u32 n = 1; n < RECIP_MAX; n++) {
		s_recip[n] = 65536 / n;
	}

	memset(s_viewport, 0, sizeof(s_viewport));
	s_status.view_x = s_out_x;
	s_status.view_y = s_out_y;
	s_status.view_width = s_out_w;
	s_status.view_height = s_out_h;
}

/* Average each output pixel's block of surface pixels, per RGB565 channel. Caller holds s_lock. */
static void scale_block(const rdpGdi *gdi, u32 x0, u32 y0, u32 x1, u32 y1)
{
	for (u32 y = y0; y < y1; y++) {
		u32 top = s_rows[y];
		u32 bottom = s_rows[y + 1];
		u16 *dst = &s_viewport[(size_t)(s_out_y + y) * RDP_VIEWPORT_WIDTH + s_out_x + x0];

		for (u32 x = x0; x < x1; x++) {
			u32 left = s_cols[x];
			u32 right = s_cols[x + 1];
			u32 n = (right - left) * (bottom - top);
			u32 r = 0;
			u32 g = 0;
			u32 b = 0;
			u32 m;

			for (u32 sy = top; sy < bottom; sy++) {
				const u16 *src = (const u16 *)(gdi->primary_buffer + (size_t)sy * gdi->stride) + left;

				for (u32 sx = left; sx < right; sx++) {
					u32 p = *src++;

					r += p >> 11;
					g += (p >> 5) & 0x3F;
					b += p & 0x1F;
				}
			}
			m = s_recip[n < RECIP_MAX ? n : RECIP_MAX - 1];
			*dst++ = (u16)((((r * m + 0x8000) >> 16) << 11) | (((g * m + 0x8000) >> 16) << 5) |
				((b * m + 0x8000) >> 16));
		}
	}
}

/* A painted rectangle of a larger surface: the output pixels whose blocks it touches. Caller holds s_lock. */
static bool scale_to_viewport(const rdpGdi *gdi, INT32 x, INT32 y, INT32 w, INT32 h)
{
	u32 x0 = (u32)x * s_out_w / s_scale_w;
	u32 y0 = (u32)y * s_out_h / s_scale_h;
	u32 x1 = ((u32)(x + w) * s_out_w + s_scale_w - 1) / s_scale_w;
	u32 y1 = ((u32)(y + h) * s_out_h + s_scale_h - 1) / s_scale_h;

	x1 = x1 > s_out_w ? s_out_w : x1;
	y1 = y1 > s_out_h ? s_out_h : y1;
	if (x0 >= x1 || y0 >= y1) {
		return false;
	}
	scale_block(gdi, x0, y0, x1, y1);
	add_changed((INT32)(s_out_x + x0), (INT32)(s_out_y + y0), (INT32)(s_out_x + x1), (INT32)(s_out_y + y1));
	return true;
}

/* Copy one painted rectangle, already clipped to the surface, into the viewport. Caller holds s_lock. */
static bool copy_to_viewport(const rdpGdi *gdi, INT32 x, INT32 y, INT32 w, INT32 h)
{
	INT32 right = x + w;
	INT32 bottom = y + h;

	if (s_scaled) {
		return scale_to_viewport(gdi, x, y, w, h);
	}
	if (right > RDP_VIEWPORT_WIDTH) {
		right = RDP_VIEWPORT_WIDTH;
	}
	if (bottom > RDP_VIEWPORT_HEIGHT) {
		bottom = RDP_VIEWPORT_HEIGHT;
	}
	if (x >= right || y >= bottom) {
		return false;
	}

	for (INT32 row = y; row < bottom; row++) {
		const BYTE *src = gdi->primary_buffer + (size_t)row * gdi->stride + (size_t)x * sizeof(u16);

		memcpy(&s_viewport[(size_t)row * RDP_VIEWPORT_WIDTH + (size_t)x], src, (size_t)(right - x) * sizeof(u16));
	}
	add_changed(x, y, right, bottom);
	return true;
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

/* The start of one update: FreeRDP has taken its update lock and is about to parse it. */
static BOOL rdp_begin_paint(rdpContext *context)
{
	(void)context;
	s_paint_start_us = diag_now_us();
	s_convert_us = 0;
	s_in_paint = true;
	return TRUE;
}

/*
 * The end of one update: the GDI has painted the surface and lists what it
 * touched. Rectangles are clipped to the surface before anything is copied;
 * one outside it is counted, since a correct update never produces one.
 */
static BOOL rdp_end_paint(rdpContext *context)
{
	rdpGdi *gdi = context->gdi;
	HGDI_WND hwnd;
	u32 rects = 0;
	u32 clipped = 0;
	bool viewport = false;
	bool first;
	u64 now = diag_now_us();
	u64 paint_us = s_in_paint ? now - s_paint_start_us : 0;
	u64 convert_us = s_convert_us;
	bool painted = s_in_paint;
	u64 copy_start;

	s_in_paint = false;
	if (!surface_ready(gdi) || gdi->primary->hdc == NULL || gdi->primary->hdc->hwnd == NULL) {
		return TRUE;
	}
	hwnd = gdi->primary->hdc->hwnd;
	if (hwnd->invalid == NULL || hwnd->invalid->null || hwnd->ninvalid <= 0) {
		return TRUE;
	}

	/* The main thread reads the viewport under the same lock. */
	lock();
	copy_start = diag_now_us();
	for (INT32 i = 0; i < hwnd->ninvalid; i++) {
		const GDI_RGN *rect = &hwnd->cinvalid[i];
		INT32 x = rect->x;
		INT32 y = rect->y;
		INT32 right = rect->x + rect->w;
		INT32 bottom = rect->y + rect->h;

		rects++;
		if (x < 0 || y < 0 || right > gdi->width || bottom > gdi->height) {
			clipped++;
			x = x < 0 ? 0 : x;
			y = y < 0 ? 0 : y;
			right = right > gdi->width ? gdi->width : right;
			bottom = bottom > gdi->height ? gdi->height : bottom;
		}
		if (x < right && y < bottom && copy_to_viewport(gdi, x, y, right - x, bottom - y)) {
			viewport = true;
		}
	}
	time_add(&s_status.perf.copy, diag_now_us() - copy_start);
	if (painted) {
		time_add(&s_status.perf.paint, paint_us);
		time_add(&s_status.perf.convert, convert_us);
	}

	first = s_status.frames == 0;
	s_status.frames++;
	if (first) {
		s_status.first_frame_ms = since(s_active_ms);
	}
	if (viewport) {
		s_status.viewport_frames++;
		s_status.viewport_seq++;
		/* The first update in the viewport after a click or key press answers the latency probe. */
		if (s_status.marker.id != 0 && s_status.marker.update_us == 0) {
			s_status.marker.update_us = now;
			s_status.marker.update_seq = s_status.viewport_seq;
		}
	}
	s_status.rects += rects;
	s_status.rects_clipped += clipped;
	stats_update(context->update);
	unlock();

	if (first) {
		diag_logf("rdp gfx: first update %lu ms after activation: %lu rect(s), bounds %ldx%ld at %ld,%ld%s",
			(unsigned long)since(s_active_ms), (unsigned long)rects, (long)hwnd->invalid->w,
			(long)hwnd->invalid->h, (long)hwnd->invalid->x, (long)hwnd->invalid->y,
			viewport ? ", in the viewport" : "");
	}
	if (clipped != 0) {
		diag_logf("rdp gfx: %lu invalid rect(s) outside the %ldx%ld surface, clipped", (unsigned long)clipped,
			(long)gdi->width, (long)gdi->height);
	}
	return TRUE;
}

/* How the desktop is laid out in the viewport, for the log. */
static const char *view_text(void)
{
	static char text[64];

	if (s_scaled) {
		snprintf(text, sizeof(text), "scaled to %ux%u at %u,%u to fit", s_out_w, s_out_h, s_out_x, s_out_y);
	} else {
		snprintf(text, sizeof(text), "shown 1:1 at 0,0");
	}
	return text;
}

/*
 * Planar decodes only 32 bpp bitmaps, and costs about 17 bytes a desktop
 * pixel. FreeRDP's codecs are set up before connecting, while the client
 * still asks for 16 bpp, so ports/freerdp/patches/0003 leaves planar out.
 * A host that answers with 32 bpp gets it here, before any bitmap arrives.
 */
static bool ensure_planar(rdpContext *context)
{
	UINT32 depth = freerdp_settings_get_uint32(context->settings, FreeRDP_ColorDepth);
	UINT32 width = freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopWidth);
	UINT32 height = freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopHeight);

	if (depth < 32 || context->codecs == NULL || context->codecs->planar != NULL) {
		return true;
	}
	if (!freerdp_client_codecs_prepare(context->codecs, FREERDP_CODEC_PLANAR, width, height)) {
		diag_logf("rdp gfx: host chose %lu bpp, planar decoder not set up", (unsigned long)depth);
		return false;
	}
	diag_logf("rdp gfx: host chose %lu bpp, planar decoder added for %lux%lu", (unsigned long)depth,
		(unsigned long)width, (unsigned long)height);
	return true;
}

static void record_size(rdpContext *context)
{
	const rdpSettings *settings = context->settings;

	lock();
	s_status.width = (u16)freerdp_settings_get_uint32(settings, FreeRDP_DesktopWidth);
	s_status.height = (u16)freerdp_settings_get_uint32(settings, FreeRDP_DesktopHeight);
	s_status.color_depth = (u8)freerdp_settings_get_uint32(settings, FreeRDP_ColorDepth);
	unlock();
}

/* A deactivation-reactivation with another size: the surface follows, the viewport stays. */
static BOOL rdp_desktop_resize(rdpContext *context)
{
	UINT32 width = freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopWidth);
	UINT32 height = freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopHeight);

	if (!gdi_resize(context->gdi, width, height)) {
		diag_logf("rdp gfx: resize to %lux%lu failed", (unsigned long)width, (unsigned long)height);
		return FALSE;
	}
	lock();
	setup_view(context->gdi);
	add_changed(0, 0, RDP_VIEWPORT_WIDTH, RDP_VIEWPORT_HEIGHT);
	s_status.viewport_seq++;
	s_status.resizes++;
	unlock();
	record_size(context);
	diag_logf("rdp gfx: desktop resized to %lux%lu, %lu bpp; %s", (unsigned long)width, (unsigned long)height,
		(unsigned long)freerdp_settings_get_uint32(context->settings, FreeRDP_ColorDepth), view_text());
	return ensure_planar(context) ? TRUE : FALSE;
}

/* --- Bitmap cache trace (T09) -------------------------------------------- */

/* FNV-1a over a rectangle's compressed data and its shape: equal hashes are taken to be equal bitmaps. */
static u32 bitmap_hash(const BITMAP_DATA *bitmap)
{
	u32 hash = 2166136261u;
	const u32 shape[] = { bitmap->width, bitmap->height, bitmap->bitsPerPixel, bitmap->compressed ? 1u : 0u };

	for (size_t i = 0; i < sizeof(shape) / sizeof(shape[0]); i++) {
		hash = (hash ^ shape[i]) * 16777619u;
	}
	for (u32 i = 0; i < bitmap->bitmapLength; i++) {
		hash = (hash ^ bitmap->bitmapDataStream[i]) * 16777619u;
	}
	/* 0 marks an empty slot. */
	return hash != 0 ? hash : 1;
}

/*
 * Every bitmap update passes through here to the GDI. Each rectangle whose
 * data matches one still in the table is a repeat: with a bitmap cache the
 * host could have sent a MemBlt order of a few bytes instead. The table is
 * small and direct-mapped, so this undercounts what a large cache would
 * catch; it answers whether one is worth its memory, not what it would save
 * exactly.
 */
static BOOL rdp_bitmap_update(rdpContext *context, const BITMAP_UPDATE *update)
{
	u32 bytes = 0;
	u32 repeats = 0;
	u32 repeat_bytes = 0;

	for (u32 i = 0; i < update->number; i++) {
		const BITMAP_DATA *bitmap = &update->rectangles[i];
		u32 hash;
		u32 *slot;

		if (bitmap->bitmapDataStream == NULL) {
			continue;
		}
		hash = bitmap_hash(bitmap);
		slot = &s_bitmap_seen[hash & (BITMAP_TRACE_SLOTS - 1)];
		bytes += bitmap->bitmapLength;
		if (*slot == hash) {
			repeats++;
			repeat_bytes += bitmap->bitmapLength;
		}
		*slot = hash;
	}

	lock();
	s_status.bitmap_rects += update->number;
	s_status.bitmap_bytes += bytes;
	s_status.bitmap_repeats += repeats;
	s_status.bitmap_repeat_bytes += repeat_bytes;
	unlock();
	return s_gdi_bitmap_update != NULL ? s_gdi_bitmap_update(context, update) : TRUE;
}

/* --- Pointer shapes ------------------------------------------------------ */

/* FreeRDP has copied the masks into the pointer; they are decoded when it is set. */
static BOOL rdp_pointer_new(rdpContext *context, rdpPointer *pointer)
{
	(void)context;
	(void)pointer;
	return TRUE;
}

static void rdp_pointer_free(rdpContext *context, rdpPointer *pointer)
{
	(void)context;
	(void)pointer;
}

/*
 * Decode the shape into the bounded buffer. A shape that does not fit is
 * counted and logged, and the session carries on with the previous one: a
 * cursor is not worth ending a session for. One that fits but does not
 * decode may have overwritten the previous one, so the system arrow takes
 * its place. The main thread copies the buffer under the same lock.
 */
static BOOL rdp_pointer_set(rdpContext *context, rdpPointer *pointer)
{
	bool fits = pointer->width > 0 && pointer->height > 0 && pointer->width <= RDP_POINTER_MAX &&
		pointer->height <= RDP_POINTER_MAX;
	bool decoded;
	bool first;

	lock();
	decoded = fits && context->gdi != NULL &&
		freerdp_image_copy_from_pointer_data((BYTE *)s_pointer, PIXEL_FORMAT_BGRA32,
			RDP_POINTER_MAX * sizeof(u32), 0, 0, pointer->width, pointer->height, pointer->xorMaskData,
			pointer->lengthXorMask, pointer->andMaskData, pointer->lengthAndMask, pointer->xorBpp,
			&context->gdi->palette);
	first = s_status.pointer_shapes == 0;
	s_status.pointer_shapes++;
	if (decoded) {
		s_pointer_width = pointer->width;
		s_pointer_height = pointer->height;
		s_pointer_hot_x = pointer->xPos < pointer->width ? pointer->xPos : 0;
		s_pointer_hot_y = pointer->yPos < pointer->height ? pointer->yPos : 0;
		s_pointer_kind = RDP_CURSOR_SHAPE;
		s_pointer_generation++;
		s_status.pointer_width = (u16)pointer->width;
		s_status.pointer_height = (u16)pointer->height;
		s_status.pointer_bpp = (u8)pointer->xorBpp;
	} else {
		s_status.pointer_errors++;
		if (fits) {
			s_pointer_width = 0;
			s_pointer_height = 0;
			s_pointer_kind = RDP_CURSOR_DEFAULT;
			s_pointer_generation++;
		}
	}
	unlock();

	if (!decoded) {
		diag_logf("rdp gfx: pointer %lux%lu %lu bpp %s", (unsigned long)pointer->width,
			(unsigned long)pointer->height, (unsigned long)pointer->xorBpp, fits ? "not decoded" : "outside 1-96 pixels, ignored");
	} else if (first) {
		diag_logf("rdp gfx: first pointer shape %lux%lu %lu bpp, hotspot %lu,%lu", (unsigned long)pointer->width,
			(unsigned long)pointer->height, (unsigned long)pointer->xorBpp, (unsigned long)pointer->xPos,
			(unsigned long)pointer->yPos);
	}
	return TRUE;
}

static void clear_pointer(rdp_cursor_kind kind)
{
	lock();
	s_pointer_width = 0;
	s_pointer_height = 0;
	s_pointer_kind = kind;
	s_pointer_generation++;
	s_status.pointer_width = 0;
	s_status.pointer_height = 0;
	s_status.pointer_bpp = 0;
	unlock();
}

static BOOL rdp_pointer_set_null(rdpContext *context)
{
	(void)context;
	clear_pointer(RDP_CURSOR_HIDDEN);
	return TRUE;
}

static BOOL rdp_pointer_set_default(rdpContext *context)
{
	(void)context;
	clear_pointer(RDP_CURSOR_DEFAULT);
	return TRUE;
}

/* The host moved the pointer (for example to a default button): the 3DS cursor follows. */
static BOOL rdp_pointer_set_position(rdpContext *context, UINT32 x, UINT32 y)
{
	(void)context;
	lock();
	s_position_x = x > UINT16_MAX ? UINT16_MAX : (u16)x;
	s_position_y = y > UINT16_MAX ? UINT16_MAX : (u16)y;
	s_position_generation++;
	unlock();
	return TRUE;
}

/* --- Main thread readers ------------------------------------------------- */

const u16 *rdp_viewport_acquire(rdp_region *changed, u32 *seq)
{
	if (!s_lock_ready) {
		return NULL;
	}

	lock();
	*changed = s_changed;
	*seq = s_status.viewport_seq;
	rdp_region_clear(&s_changed);
	return s_viewport;
}

void rdp_viewport_release(void)
{
	unlock();
}

bool rdp_cursor_get(u32 *generation, rdp_cursor *out)
{
	bool changed;

	if (!s_lock_ready) {
		return false;
	}

	lock();
	changed = *generation != s_pointer_generation;
	if (changed) {
		*generation = s_pointer_generation;
		out->kind = s_pointer_kind;
		out->width = (u16)s_pointer_width;
		out->height = (u16)s_pointer_height;
		out->hot_x = (u16)s_pointer_hot_x;
		out->hot_y = (u16)s_pointer_hot_y;
		if (s_pointer_kind == RDP_CURSOR_SHAPE) {
			for (u32 y = 0; y < s_pointer_height; y++) {
				memcpy(&out->pixels[y * RDP_POINTER_MAX], &s_pointer[y * RDP_POINTER_MAX],
					s_pointer_width * sizeof(u32));
			}
		}
	}
	unlock();
	return changed;
}

bool rdp_pointer_moved(u32 *generation, u16 *x, u16 *y)
{
	bool moved;

	if (!s_lock_ready) {
		return false;
	}

	lock();
	moved = *generation != s_position_generation;
	if (moved) {
		*generation = s_position_generation;
		*x = s_position_x;
		*y = s_position_y;
	}
	unlock();
	return moved;
}

/* --- Profile ------------------------------------------------------------- */

/*
 * FreeRDP's own pixel copies and colour conversions (freerdp_image_copy and
 * freerdp_image_copy_no_overlap) are timed by wrapping them at link time
 * (-Wl,--wrap in the Makefile). That catches every call from another
 * FreeRDP object file: the codecs writing decoded pixels in the surface
 * format, and the GDI blitting bitmaps into the surface. Calls inside
 * color.c itself are not wrapped, so nothing is counted twice.
 */
BOOL __real_freerdp_image_copy(BYTE *pDstData, DWORD DstFormat, UINT32 nDstStep, UINT32 nXDst, UINT32 nYDst,
	UINT32 nWidth, UINT32 nHeight, const BYTE *pSrcData, DWORD SrcFormat, UINT32 nSrcStep, UINT32 nXSrc,
	UINT32 nYSrc, const gdiPalette *palette, UINT32 flags);
BOOL __real_freerdp_image_copy_no_overlap(BYTE *pDstData, DWORD DstFormat, UINT32 nDstStep, UINT32 nXDst,
	UINT32 nYDst, UINT32 nWidth, UINT32 nHeight, const BYTE *pSrcData, DWORD SrcFormat, UINT32 nSrcStep,
	UINT32 nXSrc, UINT32 nYSrc, const gdiPalette *palette, UINT32 flags);
BOOL __wrap_freerdp_image_copy(BYTE *pDstData, DWORD DstFormat, UINT32 nDstStep, UINT32 nXDst, UINT32 nYDst,
	UINT32 nWidth, UINT32 nHeight, const BYTE *pSrcData, DWORD SrcFormat, UINT32 nSrcStep, UINT32 nXSrc,
	UINT32 nYSrc, const gdiPalette *palette, UINT32 flags);
BOOL __wrap_freerdp_image_copy_no_overlap(BYTE *pDstData, DWORD DstFormat, UINT32 nDstStep, UINT32 nXDst,
	UINT32 nYDst, UINT32 nWidth, UINT32 nHeight, const BYTE *pSrcData, DWORD SrcFormat, UINT32 nSrcStep,
	UINT32 nXSrc, UINT32 nYSrc, const gdiPalette *palette, UINT32 flags);

BOOL __wrap_freerdp_image_copy(BYTE *pDstData, DWORD DstFormat, UINT32 nDstStep, UINT32 nXDst, UINT32 nYDst,
	UINT32 nWidth, UINT32 nHeight, const BYTE *pSrcData, DWORD SrcFormat, UINT32 nSrcStep, UINT32 nXSrc,
	UINT32 nYSrc, const gdiPalette *palette, UINT32 flags)
{
	u64 start = diag_now_us();
	BOOL ok = __real_freerdp_image_copy(pDstData, DstFormat, nDstStep, nXDst, nYDst, nWidth, nHeight, pSrcData,
		SrcFormat, nSrcStep, nXSrc, nYSrc, palette, flags);

	/* Only the connection thread paints; outside an update the time is not attributed. */
	if (s_in_paint) {
		s_convert_us += diag_now_us() - start;
	}
	return ok;
}

BOOL __wrap_freerdp_image_copy_no_overlap(BYTE *pDstData, DWORD DstFormat, UINT32 nDstStep, UINT32 nXDst,
	UINT32 nYDst, UINT32 nWidth, UINT32 nHeight, const BYTE *pSrcData, DWORD SrcFormat, UINT32 nSrcStep,
	UINT32 nXSrc, UINT32 nYSrc, const gdiPalette *palette, UINT32 flags)
{
	u64 start = diag_now_us();
	BOOL ok = __real_freerdp_image_copy_no_overlap(pDstData, DstFormat, nDstStep, nXDst, nYDst, nWidth, nHeight,
		pSrcData, SrcFormat, nSrcStep, nXSrc, nYSrc, palette, flags);

	if (s_in_paint) {
		s_convert_us += diag_now_us() - start;
	}
	return ok;
}

void rdp_graphics_time_rx(u32 us)
{
	lock();
	if (s_status.active) {
		time_add(&s_status.perf.rx, us);
	}
	unlock();
}

void rdp_graphics_time_send(u32 us, bool ok)
{
	lock();
	time_add(&s_status.perf.send, us);
	if (!ok) {
		s_status.perf.send_errors++;
	}
	unlock();
}

void rdp_graphics_input_dropped(void)
{
	if (!s_lock_ready) {
		return;
	}
	lock();
	s_status.perf.input_dropped++;
	unlock();
}

void rdp_graphics_marker_sent(const char *what, u64 queued_us, u64 sent_us)
{
	rdp_marker *marker = &s_status.marker;

	lock();
	/* One probe at a time: a newer input waits until the last one is answered or given up. */
	if (marker->id == 0 || marker->update_us != 0 || sent_us - marker->sent_us > MARKER_TIMEOUT_US) {
		u32 id = marker->id + 1;

		memset(marker, 0, sizeof(*marker));
		marker->id = id;
		snprintf(marker->what, sizeof(marker->what), "%s", what);
		marker->queued_us = queued_us;
		marker->sent_us = sent_us;
	}
	unlock();
}

static u32 ms_of(u64 us)
{
	return (u32)((us + 500) / 1000);
}

/* Per mille of the interval, for "x.y%" without floating point in the log. */
static u32 share(u64 us, u32 interval_ms)
{
	return interval_ms == 0 ? 0 : (u32)(us / interval_ms);
}

/* One line every PERF_LOG_MS: what the connection thread did since the last one. */
static void log_perf(bool final)
{
	rdp_graphics st;
	rdp_perf delta;
	u32 interval_ms;
	u32 frames;
	diag_mem mem;

	rdp_graphics_get(&st);
	interval_ms = st.perf.session_ms - s_perf_logged.session_ms;
	frames = st.frames - s_frames_logged;
	delta.rx.total_us = st.perf.rx.total_us - s_perf_logged.rx.total_us;
	delta.paint.total_us = st.perf.paint.total_us - s_perf_logged.paint.total_us;
	delta.convert.total_us = st.perf.convert.total_us - s_perf_logged.convert.total_us;
	delta.copy.total_us = st.perf.copy.total_us - s_perf_logged.copy.total_us;
	delta.send.count = st.perf.send.count - s_perf_logged.send.count;
	s_perf_logged = st.perf;
	s_frames_logged = st.frames;
	diag_mem_sample(&mem);

	if (interval_ms == 0 || (frames == 0 && delta.send.count == 0 && !final)) {
		return;
	}
	diag_logf("rdp perf %lu ms: %lu upd, rx %lu ms (%lu.%lu%%), paint %lu (convert %lu), copy %lu ms; %lu input; heap %luK",
		(unsigned long)interval_ms, (unsigned long)frames, (unsigned long)ms_of(delta.rx.total_us),
		(unsigned long)(share(delta.rx.total_us, interval_ms) / 10),
		(unsigned long)(share(delta.rx.total_us, interval_ms) % 10), (unsigned long)ms_of(delta.paint.total_us),
		(unsigned long)ms_of(delta.convert.total_us), (unsigned long)ms_of(delta.copy.total_us),
		(unsigned long)delta.send.count, (unsigned long)(mem.heap_used / 1024));
}

static void log_timing(const char *name, const rdp_timing *timing)
{
	diag_logf("rdp time %-7s %6lu x, total %6lu ms, mean %5lu us, max %6lu us", name, (unsigned long)timing->count,
		(unsigned long)ms_of(timing->total_us),
		(unsigned long)(timing->count ? timing->total_us / timing->count : 0), (unsigned long)timing->max_us);
}

/* --- Session ------------------------------------------------------------- */

bool rdp_graphics_start(freerdp *instance)
{
	rdpContext *context = instance->context;
	rdpSettings *settings = context->settings;
	rdpPointer pointer;
	UINT32 surface_commands;
	bool classic;

	if (!gdi_init(instance, PIXEL_FORMAT_RGB16)) {
		return false;
	}
	if (!surface_ready(context->gdi)) {
		diag_logf("rdp gfx: GDI surface is not RGB565");
		return false;
	}

	context->update->BeginPaint = rdp_begin_paint;
	context->update->EndPaint = rdp_end_paint;
	context->update->DesktopResize = rdp_desktop_resize;
	/* gdi_init() has just set the GDI's own; never wrap the wrapper. */
	if (context->update->BitmapUpdate != rdp_bitmap_update) {
		s_gdi_bitmap_update = context->update->BitmapUpdate;
		context->update->BitmapUpdate = rdp_bitmap_update;
	}
	memset(s_bitmap_seen, 0, sizeof(s_bitmap_seen));

	memset(&pointer, 0, sizeof(pointer));
	pointer.size = sizeof(pointer);
	pointer.New = rdp_pointer_new;
	pointer.Free = rdp_pointer_free;
	pointer.Set = rdp_pointer_set;
	pointer.SetNull = rdp_pointer_set_null;
	pointer.SetDefault = rdp_pointer_set_default;
	pointer.SetPosition = rdp_pointer_set_position;
	graphics_register_pointer(context->graphics, &pointer);

	stats_resolve();
	record_size(context);
	if (!ensure_planar(context)) {
		return false;
	}

	/* A surface frame marker may still be agreed: it carries no pixels. */
	surface_commands = freerdp_settings_get_uint32(settings, FreeRDP_SurfaceCommandsSupported);
	classic = (surface_commands & (SURFCMDS_SET_SURFACE_BITS | SURFCMDS_STREAM_SURFACE_BITS)) == 0 &&
		!freerdp_settings_get_bool(settings, FreeRDP_SupportGraphicsPipeline);

	s_active_ms = diag_now_ms();
	s_perf_log_ms = s_active_ms;
	lock();
	s_status.active = true;
	s_status.classic = classic;
	memset(&s_status.perf, 0, sizeof(s_status.perf));
	setup_view(context->gdi);
	add_changed(0, 0, RDP_VIEWPORT_WIDTH, RDP_VIEWPORT_HEIGHT);
	unlock();

	diag_logf("rdp gfx: negotiated %lux%lu %lu bpp, GDI RGB565 %lu KiB, %s",
		(unsigned long)context->gdi->width, (unsigned long)context->gdi->height,
		(unsigned long)freerdp_settings_get_uint32(settings, FreeRDP_ColorDepth),
		(unsigned long)((u32)context->gdi->height * context->gdi->stride / 1024),
		classic ? "classic updates" : "SURFACE COMMANDS OR GFX NEGOTIATED");
	diag_logf("rdp gfx: desktop %s in the 400x240 viewport", view_text());
	diag_logf("rdp gfx: surface cmds 0x%lX, pointer cache %lu/%lu, large pointers 0x%lX, fast-path %s",
		(unsigned long)surface_commands,
		(unsigned long)freerdp_settings_get_uint32(settings, FreeRDP_PointerCacheSize),
		(unsigned long)freerdp_settings_get_uint32(settings, FreeRDP_ColorPointerCacheSize),
		(unsigned long)freerdp_settings_get_uint32(settings, FreeRDP_LargePointerFlag),
		freerdp_settings_get_bool(settings, FreeRDP_FastPathOutput) ? "on" : "off");
	return true;
}

void rdp_graphics_stop(freerdp *instance)
{
	lock();
	s_status.active = false;
	s_snapshot_requested = false;
	s_status.snapshot_pending = false;
	unlock();
	gdi_free(instance);
}

/* --- Snapshots ----------------------------------------------------------- */

/*
 * newlib's default 1 KiB stdio buffer turns a snapshot into hundreds of
 * small SD writes: about 3.7 s for two 400 x 240 files on a New 3DS, all of
 * it blocking the session. One buffer, used by one file at a time.
 */
static char s_file_buffer[64 * 1024];

static FILE *open_snapshot(const char *path)
{
	FILE *file = fopen(path, "wb");

	if (file != NULL && setvbuf(file, s_file_buffer, _IOFBF, sizeof(s_file_buffer)) != 0) {
		diag_logf("rdp gfx: snapshot buffer not set");
	}
	return file;
}

static void put16(BYTE *p, u32 value)
{
	p[0] = (BYTE)value;
	p[1] = (BYTE)(value >> 8);
}

static void put32(BYTE *p, u32 value)
{
	put16(p, value);
	put16(p + 2, value >> 16);
}

/* A bottom-up BMP header: 16 bpp RGB565 with BI_BITFIELDS masks, or 24 bpp BI_RGB. */
static size_t bmp_header(BYTE *header, u32 width, u32 height, u32 bpp)
{
	size_t size = bpp == 16 ? 14 + 40 + 12 : 14 + 40;
	u32 row = (width * (bpp / 8) + 3) & ~3u;

	memset(header, 0, size);
	header[0] = 'B';
	header[1] = 'M';
	put32(header + 2, (u32)size + row * height);
	put32(header + 10, (u32)size);
	put32(header + 14, 40);
	put32(header + 18, width);
	put32(header + 22, height);
	put16(header + 26, 1);
	put16(header + 28, bpp);
	put32(header + 30, bpp == 16 ? 3 : 0);
	put32(header + 34, row * height);
	if (bpp == 16) {
		put32(header + 54, 0xF800);
		put32(header + 58, 0x07E0);
		put32(header + 62, 0x001F);
	}
	return size;
}

static bool write_rgb565(const char *path, const BYTE *pixels, size_t stride, u32 width, u32 height)
{
	static const BYTE pad[3];
	BYTE header[66];
	size_t header_size = bmp_header(header, width, height, 16);
	size_t row = (size_t)width * sizeof(u16);
	size_t padding = ((row + 3) & ~(size_t)3) - row;
	FILE *file = open_snapshot(path);
	bool ok;

	if (file == NULL) {
		return false;
	}
	ok = fwrite(header, 1, header_size, file) == header_size;
	for (u32 y = height; ok && y-- > 0;) {
		ok = fwrite(pixels + (size_t)y * stride, 1, row, file) == row &&
			(padding == 0 || fwrite(pad, 1, padding, file) == padding);
	}
	return fclose(file) == 0 && ok;
}

/* The pointer over mid grey, so its transparent parts show. */
static bool write_pointer(const char *path)
{
	BYTE header[54];
	BYTE row[RDP_POINTER_MAX * 3 + 3];
	size_t header_size = bmp_header(header, s_pointer_width, s_pointer_height, 24);
	size_t row_size = ((size_t)s_pointer_width * 3 + 3) & ~(size_t)3;
	FILE *file = open_snapshot(path);
	bool ok;

	if (file == NULL) {
		return false;
	}
	ok = fwrite(header, 1, header_size, file) == header_size;
	for (u32 y = s_pointer_height; ok && y-- > 0;) {
		memset(row, 0, sizeof(row));
		for (u32 x = 0; x < s_pointer_width; x++) {
			const BYTE *bgra = (const BYTE *)&s_pointer[y * RDP_POINTER_MAX + x];
			u32 alpha = bgra[3];

			for (int c = 0; c < 3; c++) {
				row[x * 3 + c] = (BYTE)((bgra[c] * alpha + 0x80 * (255 - alpha)) / 255);
			}
		}
		ok = fwrite(row, 1, row_size, file) == row_size;
	}
	return fclose(file) == 0 && ok;
}

static void snapshot(rdpContext *context, const char *why)
{
	const rdpGdi *gdi = context->gdi;
	u64 start = diag_now_ms();
	bool desktop;
	bool viewport;
	bool pointer = false;
	u32 ms;

	if (!surface_ready(gdi)) {
		return;
	}

	desktop = write_rgb565(SNAPSHOT_DESKTOP, gdi->primary_buffer, gdi->stride, (u32)gdi->width, (u32)gdi->height);
	viewport = write_rgb565(SNAPSHOT_VIEWPORT, (const BYTE *)s_viewport, RDP_VIEWPORT_WIDTH * sizeof(u16),
		RDP_VIEWPORT_WIDTH, RDP_VIEWPORT_HEIGHT);
	if (s_pointer_width > 0) {
		pointer = write_pointer(SNAPSHOT_POINTER);
	}
	ms = since(start);

	lock();
	if (desktop && viewport) {
		s_status.snapshots++;
		snprintf(s_status.snapshot_note, sizeof(s_status.snapshot_note), "saved %s, %lu ms", why, (unsigned long)ms);
	} else {
		snprintf(s_status.snapshot_note, sizeof(s_status.snapshot_note), "snapshot FAILED (SD card?)");
	}
	unlock();

	diag_stage("snapshot", desktop && viewport, ms, "%s: desktop.bmp %ldx%ld %s, viewport.bmp %s, pointer.bmp %s",
		why, (long)gdi->width, (long)gdi->height, desktop ? "ok" : "FAIL", viewport ? "ok" : "FAIL",
		s_pointer_width == 0 ? "none" : (pointer ? "ok" : "FAIL"));
}

void rdp_graphics_poll(rdpContext *context)
{
	bool requested;
	u64 now = diag_now_ms();

	if (s_status.active && now - s_perf_log_ms >= PERF_LOG_MS) {
		s_perf_log_ms = now;
		log_perf(false);
	}

	lock();
	requested = s_snapshot_requested;
	s_snapshot_requested = false;
	unlock();

	if (requested) {
		snapshot(context, "on request");
		lock();
		s_status.snapshot_pending = false;
		unlock();
	}
}

void rdp_graphics_finish(rdpContext *context)
{
	rdp_graphics st;

	lock();
	if (s_status.active) {
		stats_update(context->update);
	}
	st = s_status;
	unlock();
	if (!st.active) {
		return;
	}

	if (st.frames > 0) {
		snapshot(context, "at session end");
	}
	log_update_types(context->update);
	diag_logf("rdp gfx: %lux%lu %u bpp %s; %lu updates (%lu in viewport), first %lu ms after activation",
		(unsigned long)st.width, (unsigned long)st.height, st.color_depth, st.classic ? "classic" : "NOT classic",
		(unsigned long)st.frames, (unsigned long)st.viewport_frames, (unsigned long)st.first_frame_ms);
	diag_logf("rdp gfx: %lu bitmap updates, %lu orders, %lu cache orders, %lu surface bits, %lu resizes",
		(unsigned long)st.bitmap_updates, (unsigned long)st.orders, (unsigned long)st.cache_orders,
		(unsigned long)st.surface_bits, (unsigned long)st.resizes);
	diag_logf("rdp gfx: %lu rects, %lu outside the surface; %lu pointer shapes, %lu not decoded",
		(unsigned long)st.rects, (unsigned long)st.rects_clipped, (unsigned long)st.pointer_shapes,
		(unsigned long)st.pointer_errors);
	diag_logf("rdp cache trace: %lu bitmap rects, %lu KB; %lu repeated a recent one (%lu KB, %lu%% of bytes)",
		(unsigned long)st.bitmap_rects, (unsigned long)(st.bitmap_bytes / 1024), (unsigned long)st.bitmap_repeats,
		(unsigned long)(st.bitmap_repeat_bytes / 1024),
		(unsigned long)(st.bitmap_bytes ? (u64)st.bitmap_repeat_bytes * 100 / st.bitmap_bytes : 0));

	log_perf(true);
	rdp_graphics_get(&st);
	log_timing("rx", &st.perf.rx);
	log_timing("paint", &st.perf.paint);
	log_timing("convert", &st.perf.convert);
	log_timing("copy", &st.perf.copy);
	log_timing("send", &st.perf.send);
	diag_logf("rdp profile over %lu ms: rx %lu.%lu%% busy; decode %lu ms, convert %lu ms, copy %lu ms; "
		  "%lu input sent, %lu refused, %lu dropped",
		(unsigned long)st.perf.session_ms, (unsigned long)(share(st.perf.rx.total_us, st.perf.session_ms) / 10),
		(unsigned long)(share(st.perf.rx.total_us, st.perf.session_ms) % 10),
		(unsigned long)ms_of(st.perf.paint.total_us - st.perf.convert.total_us),
		(unsigned long)ms_of(st.perf.convert.total_us), (unsigned long)ms_of(st.perf.copy.total_us),
		(unsigned long)st.perf.send.count, (unsigned long)st.perf.send_errors,
		(unsigned long)st.perf.input_dropped);
}
