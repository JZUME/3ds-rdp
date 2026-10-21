#ifndef PLATFORM_NET_H
#define PLATFORM_NET_H

#include <3ds.h>
#include <stdbool.h>

typedef enum {
	NET_STAGE_INIT,
	NET_STAGE_WIFI,
	NET_STAGE_DNS,
	NET_STAGE_SOCKET,
	NET_STAGE_CONNECT,
	NET_STAGE_CLOSE,
	NET_STAGE_COUNT,
} net_stage;

typedef struct {
	bool ok;
	net_stage failed_stage; /* only meaningful when ok is false */
	int error;              /* errno, or a getaddrinfo EAI_* code for NET_STAGE_DNS */
	u32 dns_ms;
	u32 connect_ms;
	u32 total_ms;
	char peer[16];          /* resolved IPv4 address */
} net_result;

/*
 * Called after each ~20 ms wait while a non-blocking connect is pending, with
 * the time spent so far. Return false to cancel the connect (ECANCELED).
 */
typedef bool (*net_wait_fn)(u32 elapsed_ms, u32 timeout_ms);

bool net_init(void);
void net_exit(void);
bool net_ready(void);

/*
 * Resolve host and open a TCP connection to host:port within timeout_ms,
 * each stage reported through diag (DNS uses the system resolver, which
 * applies its own timeout). Returns the connected socket (left
 * non-blocking), or -1 with out set. The caller closes it. FreeRDP's
 * TCPConnect callback uses it, since the 3DS stack's SO_ERROR and poll()
 * cannot be trusted to report connect completion (T02).
 */
int net_tcp_connect(const char *host, u16 port, u32 timeout_ms, net_wait_fn wait, net_result *out);

const char *net_stage_name(net_stage stage);
const char *net_error_text(const net_result *result);

#endif
