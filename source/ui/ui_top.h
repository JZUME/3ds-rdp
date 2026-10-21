#ifndef UI_UI_TOP_H
#define UI_UI_TOP_H

/*
 * The top screen while choosing a host: the selected profile, and the
 * buttons that edit and select it. Private to source/ui/: the public calls
 * are in ui/ui.h.
 */

#include <3ds.h>

#include "diag/diag.h"

/*
 * The connect timeout, and before T13 the one host and port, were kept
 * here by the T02 harness. Only read: the first profile is made from its
 * host and port once.
 */
#define TOP_CONFIG_PATH DIAG_DIR "/net-test.cfg"

/* Read TOP_CONFIG_PATH. Before hosts_init(). */
void top_init(void);

/* The host and port TOP_CONFIG_PATH held; an empty host if none. */
void top_legacy_target(const char **host, u16 *port);

#endif
