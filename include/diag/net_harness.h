#ifndef DIAG_NET_HARNESS_H
#define DIAG_NET_HARNESS_H

#include <3ds.h>

/*
 * T02 TCP probe harness: a configurable host/port, single or repeated
 * open/close attempts, and a summary per run. Config is read from
 * NET_HARNESS_CONFIG_PATH and saved back when edited on the console.
 */

#define NET_HARNESS_CONFIG_PATH DIAG_DIR "/net-test.cfg"

void net_harness_init(void);
void net_harness_draw(void);

/* Handle one frame of input and run at most one probe. */
void net_harness_update(u32 keys_down, u32 keys_held);

/* The configured target, shared with the RDP probe (T05). */
const char *net_harness_host(void);
u16 net_harness_port(void);
u32 net_harness_timeout_ms(void);

#endif
