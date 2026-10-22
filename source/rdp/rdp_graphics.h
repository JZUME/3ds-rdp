#ifndef RDP_RDP_GRAPHICS_H
#define RDP_RDP_GRAPHICS_H

/*
 * Classic graphics for the FreeRDP backend (T07, T08). Private to
 * source/rdp/: rdp_client.c and rdp_input.c call these from the connection
 * thread unless noted.
 */

#include "rdp/rdp.h"

#include <freerdp/freerdp.h>

/* Main thread, before the connection thread starts. */
void rdp_graphics_reset(void);

/*
 * What the client advertises: classic bitmap updates and orders, pointer
 * shapes, the desktop size; with pipeline, the graphics pipeline at 32 bpp
 * as well (T18).
 */
bool rdp_graphics_settings(rdpSettings *settings, u16 width, u16 height, bool pipeline);

/* After FreeRDP has read the host's Demand Active, before it writes the Confirm Active. */
void rdp_graphics_confirm_active(rdpSettings *settings);

/* PostConnect and PostDisconnect: the GDI surface, the paint and pointer callbacks. */
bool rdp_graphics_start(freerdp *instance);
void rdp_graphics_stop(freerdp *instance);

/*
 * A server redirection inside the session has connected again (T18):
 * FreeRDP has set its decoders up afresh, PostConnect is not called again.
 */
void rdp_graphics_reconnected(rdpContext *context);

/* Session loop, between updates: write a requested snapshot. */
void rdp_graphics_poll(rdpContext *context);

/* Session over, before freerdp_disconnect(): the update counts. Writes no snapshot (T20). */
void rdp_graphics_finish(rdpContext *context);

/* Any thread. */
void rdp_graphics_get(rdp_graphics *out);

/* Profile (T08): one freerdp_check_event_handles() call, one input event sent. */
void rdp_graphics_time_rx(u32 us);
void rdp_graphics_time_send(u32 us, bool ok);
/* Any thread: an input event did not fit in the queue. */
void rdp_graphics_input_dropped(void);
/* A click or key press was sent: start a latency probe unless one is still waiting. */
void rdp_graphics_marker_sent(const char *what, u64 queued_us, u64 sent_us);

#endif
