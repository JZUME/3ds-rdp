#ifndef DIAG_NET_HARNESS_H
#define DIAG_NET_HARNESS_H

#include <3ds.h>

/*
 * T02 TCP probe harness: single or repeated open/close attempts to the
 * selected connection profile's host and port (T13), and a summary per
 * run. The timeout and the number of attempts are read from
 * NET_HARNESS_CONFIG_PATH.
 */

#define NET_HARNESS_CONFIG_PATH DIAG_DIR "/net-test.cfg"

void net_harness_init(void);
void net_harness_draw(void);

/* Handle one frame of input and run at most one probe. */
void net_harness_update(u32 keys_down, u32 keys_held);

/* The TCP connect timeout, shared with the RDP probe (T05). */
u32 net_harness_timeout_ms(void);

/*
 * The host and port NET_HARNESS_CONFIG_PATH held before T13 moved them
 * into connection profiles: the first profile is made from them once.
 */
void net_harness_legacy_target(const char **host, u16 *port);

#endif
