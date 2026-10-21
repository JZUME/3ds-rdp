#ifndef RDP_RDP_PIPELINE_H
#define RDP_RDP_PIPELINE_H

/*
 * The graphics pipeline for the FreeRDP backend (T18). Private to
 * source/rdp/: rdp_client.c and rdp_graphics.c call these from the
 * connection thread unless noted.
 */

#include "rdp/rdp.h"

#include <freerdp/freerdp.h>

/* Main thread, before the connection thread starts. */
void rdp_pipeline_reset(void);

/* Open the GDI's pipeline when the host opens the rdpgfx channel, and close it with the channel. */
bool rdp_pipeline_subscribe(rdpContext *context);
void rdp_pipeline_unsubscribe(rdpContext *context);

/* Any thread. */
void rdp_pipeline_get(rdp_pipeline *out);

/* With the graphics profile (rdp_graphics.c): what the pipeline did since the last line, or in all. */
void rdp_pipeline_log(bool final);

#endif
