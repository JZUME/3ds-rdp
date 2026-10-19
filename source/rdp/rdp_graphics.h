#ifndef RDP_RDP_GRAPHICS_H
#define RDP_RDP_GRAPHICS_H

/*
 * Classic graphics for the FreeRDP backend (T07). Private to source/rdp/:
 * rdp_client.c calls these from its callbacks and connection thread.
 */

#include "rdp/rdp.h"

#include <freerdp/freerdp.h>

/* Main thread, before the connection thread starts. */
void rdp_graphics_reset(void);

/* What the client advertises: classic bitmap updates and orders, pointer shapes, the desktop size. */
bool rdp_graphics_settings(rdpSettings *settings, u16 width, u16 height);

/* After FreeRDP has read the host's Demand Active, before it writes the Confirm Active. */
void rdp_graphics_confirm_active(rdpSettings *settings);

/* PostConnect and PostDisconnect: the GDI surface, the paint and pointer callbacks. */
bool rdp_graphics_start(freerdp *instance);
void rdp_graphics_stop(freerdp *instance);

/* Session loop, between updates: write a requested snapshot. */
void rdp_graphics_poll(rdpContext *context);

/* Session over, before freerdp_disconnect(): last snapshot and the update counts. */
void rdp_graphics_finish(rdpContext *context);

/* Any thread. */
void rdp_graphics_get(rdp_graphics *out);

#endif
