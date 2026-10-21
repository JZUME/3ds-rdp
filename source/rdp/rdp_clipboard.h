#ifndef RDP_RDP_CLIPBOARD_H
#define RDP_RDP_CLIPBOARD_H

/*
 * Clipboard channel for the FreeRDP backend (T15). Private to source/rdp/:
 * the main thread's calls are rdp_clip_*() in rdp/rdp.h.
 */

#include "rdp/rdp.h"

#include <freerdp/freerdp.h>

/* Main thread, before the connection thread starts: both texts wiped, counts cleared. */
void rdp_clipboard_reset(bool enabled);

/* The channel's settings: asked for or left out, text only, no channel thread. */
bool rdp_clipboard_settings(rdpSettings *settings, bool enabled);

/* After the context is created: follow the channel and put the size guard on what it receives. */
bool rdp_clipboard_attach(rdpContext *context);
void rdp_clipboard_detach(rdpContext *context);

/* Connection thread, each pass of the session loop: send what the main thread asked for. */
void rdp_clipboard_poll(void);

/* Connection thread, once the session has ended: the summary logged, both texts wiped. */
void rdp_clipboard_finish(void);

#endif
