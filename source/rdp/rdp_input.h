#ifndef RDP_RDP_INPUT_H
#define RDP_RDP_INPUT_H

/*
 * Input queue for the FreeRDP backend (T08). Private to source/rdp/: the
 * public queueing calls are in rdp/rdp.h.
 */

#include "rdp/rdp.h"

#include <freerdp/freerdp.h>

/* Main thread, before the connection thread starts: empty and closed. */
bool rdp_input_reset(void);

/* Connection thread: accept events once the session is active; closing drops what is queued. */
void rdp_input_open(bool open);

/* Set while events are queued: rdp_client.c waits on it with FreeRDP's handles. */
HANDLE rdp_input_event(void);

/* Any thread: end the connection thread's wait without queueing anything (a zoom or pan to apply, T10). */
void rdp_input_wake(void);

/* Connection thread: send everything queued, in order. */
void rdp_input_flush(rdpContext *context);

#endif
