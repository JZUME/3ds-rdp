#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <3ds.h>

#include "diag/diag.h"
#include "platform/net.h"

#define SOC_ALIGN 0x1000
#define SOC_BUFFER_SIZE 0x100000

static u32 *s_soc_buffer;
static bool s_soc_ready;
static bool s_ac_ready;

bool net_init(void)
{
	Result rc;
	u64 start = diag_now_ms();

	if (s_soc_ready) {
		return true;
	}

	s_soc_buffer = memalign(SOC_ALIGN, SOC_BUFFER_SIZE);
	if (s_soc_buffer == NULL) {
		diag_stage("soc", false, 0, "no memory for %d KiB buffer", SOC_BUFFER_SIZE / 1024);
		return false;
	}

	rc = socInit(s_soc_buffer, SOC_BUFFER_SIZE);
	if (R_FAILED(rc)) {
		diag_stage("soc", false, (u32)(diag_now_ms() - start), "socInit 0x%08lX", (unsigned long)rc);
		free(s_soc_buffer);
		s_soc_buffer = NULL;
		return false;
	}
	s_soc_ready = true;

	/* ac is only used to report Wi-Fi state; sockets still work without it. */
	s_ac_ready = R_SUCCEEDED(acInit());

	diag_stage("soc", true, (u32)(diag_now_ms() - start), "%d KiB buffer", SOC_BUFFER_SIZE / 1024);
	return true;
}

void net_exit(void)
{
	if (s_ac_ready) {
		acExit();
		s_ac_ready = false;
	}

	if (s_soc_ready) {
		socExit();
		s_soc_ready = false;
	}

	free(s_soc_buffer);
	s_soc_buffer = NULL;
}

bool net_ready(void)
{
	return s_soc_ready;
}

const char *net_stage_name(net_stage stage)
{
	static const char *const names[NET_STAGE_COUNT] = {
		[NET_STAGE_INIT] = "init",
		[NET_STAGE_WIFI] = "wifi",
		[NET_STAGE_DNS] = "dns",
		[NET_STAGE_SOCKET] = "socket",
		[NET_STAGE_CONNECT] = "connect",
		[NET_STAGE_CLOSE] = "close",
	};

	return stage < NET_STAGE_COUNT ? names[stage] : "?";
}

const char *net_error_text(const net_result *result)
{
	if (result->ok) {
		return "ok";
	}

	switch (result->failed_stage) {
	case NET_STAGE_INIT:
		return "socket service not running";
	case NET_STAGE_WIFI:
		return "Wi-Fi not connected";
	case NET_STAGE_DNS:
		return gai_strerror(result->error);
	default:
		break;
	}

	switch (result->error) {
	case ETIMEDOUT:
		return "timed out (unreachable/filtered)";
	case ECONNREFUSED:
		return "refused (nothing listening)";
	case ECONNRESET:
		/* The 3DS stack reports a refused connect as a reset. */
		return result->failed_stage == NET_STAGE_CONNECT ? "refused/reset by host" : "reset by peer";
	case EHOSTUNREACH:
		return "host unreachable";
	case ENETUNREACH:
		return "network unreachable";
	case ECANCELED:
		return "cancelled";
	default:
		break;
	}

	/* newlib returns "" for numbers it has no text for; always show something. */
	if (strerror(result->error)[0] == '\0') {
		static char unknown[24];
		snprintf(unknown, sizeof(unknown), "error %d", result->error);
		return unknown;
	}
	return strerror(result->error);
}

typedef struct {
	int polls;          /* poll slices waited */
	int revents;        /* last revents, raw 3DS flags */
	int recheck;        /* errno from the last connect() recheck, 0 if none */
	int peek;           /* errno from the last recv() peek, 0 if none */
	int so_error;       /* raw 3DS stack value, logged only */
	const char *by;     /* which check decided the outcome */
} connect_trace;

static u32 since(u64 start)
{
	return (u32)(diag_now_ms() - start);
}

static bool fail(net_result *out, net_stage stage, int error, u64 stage_start)
{
	out->ok = false;
	out->failed_stage = stage;
	out->error = error;
	diag_stage(net_stage_name(stage), false, since(stage_start), "%s", net_error_text(out));
	return false;
}

static bool check_wifi(net_result *out)
{
	u64 start = diag_now_ms();
	u32 status = 0;
	struct in_addr local;

	if (s_ac_ready && R_SUCCEEDED(ACU_GetWifiStatus(&status)) && status == 0) {
		return fail(out, NET_STAGE_WIFI, ENETDOWN, start);
	}

	local.s_addr = (in_addr_t)gethostid();
	diag_stage("wifi", true, since(start), "local %s", inet_ntoa(local));
	return true;
}

static bool resolve(const char *host, u16 port, struct sockaddr_in *addr, net_result *out)
{
	u64 start = diag_now_ms();
	struct addrinfo hints;
	struct addrinfo *res = NULL;
	int rc;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;

	rc = getaddrinfo(host, NULL, &hints, &res);
	out->dns_ms = since(start);
	if (rc != 0 || res == NULL) {
		if (res != NULL) {
			freeaddrinfo(res);
		}
		return fail(out, NET_STAGE_DNS, rc != 0 ? rc : EAI_NONAME, start);
	}

	memcpy(addr, res->ai_addr, sizeof(*addr));
	freeaddrinfo(res);
	addr->sin_family = AF_INET;
	addr->sin_port = htons(port);

	snprintf(out->peer, sizeof(out->peer), "%s", inet_ntoa(addr->sin_addr));
	diag_stage("dns", true, out->dns_ms, "%s", out->peer);
	return true;
}

/* Wait in short slices: on hardware poll did not wake when a connect completed. */
#define CONNECT_POLL_SLICE_MS 20

/* Socket calls should return within milliseconds; log any that stall. */
#define SLOW_CALL_MS 500

static void note_slow(const char *call, u64 start)
{
	int saved = errno;
	u32 ms = since(start);

	if (ms >= SLOW_CALL_MS) {
		diag_logf("slow %s: %lu ms", call, (unsigned long)ms);
	}
	errno = saved;
}

/*
 * Peek at a socket whose connect() is still reported as pending. Returns 0
 * if it is connected (no data yet, data waiting or an orderly close),
 * ENOTCONN if it is still connecting, or the error that ended it.
 */
static int peek_state(int fd)
{
	u64 start = diag_now_ms();
	char byte;
	ssize_t rc = recv(fd, &byte, 1, MSG_PEEK);
	int err = rc >= 0 ? 0 : errno;

	note_slow("recv", start);
	return (err == EAGAIN || err == EWOULDBLOCK) ? 0 : err;
}

/* connect() with stall logging. Returns 0 or an errno value. */
static int try_connect(int fd, const struct sockaddr_in *addr)
{
	u64 start = diag_now_ms();
	int rc = connect(fd, (const struct sockaddr *)addr, sizeof(*addr));
	int err = rc == 0 ? 0 : errno;

	note_slow("connect", start);
	return err;
}

/*
 * Non-blocking connect bounded by timeout_ms. Returns 0 or an errno value.
 *
 * On a New 3DS, SO_ERROR still read EINPROGRESS after the connection was up,
 * poll only returned at its timeout, and getpeername() succeeded on a socket
 * the host had refused, so none of them decides the outcome. After each
 * poll slice:
 *   1. connect() again: EISCONN means connected, EALREADY/EINPROGRESS means
 *      pending, anything else is the failure.
 *   2. If still pending but poll reported POLLOUT, peek with recv(): that
 *      separates connected, still connecting and failed.
 * wait, if set, is called after every slice and can cancel (ECANCELED).
 */
static int connect_bounded(int fd, const struct sockaddr_in *addr, u32 timeout_ms, net_wait_fn wait,
	connect_trace *trace)
{
	u64 begin = diag_now_ms();
	u64 deadline = begin + timeout_ms;
	int flags = fcntl(fd, F_GETFL, 0);
	int result;

	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
		return errno;
	}

	result = try_connect(fd, addr);
	if (result != EINPROGRESS) {
		return result;
	}

	for (;;) {
		struct pollfd pfd;
		u64 now = diag_now_ms();
		u64 left = deadline > now ? deadline - now : 0;
		int rc;

		pfd.fd = fd;
		pfd.events = POLLOUT;
		pfd.revents = 0;

		rc = poll(&pfd, 1, (int)(left < CONNECT_POLL_SLICE_MS ? left : CONNECT_POLL_SLICE_MS));
		note_slow("poll", now);
		if (rc < 0) {
			result = errno;
			break;
		}
		trace->polls++;
		trace->revents = pfd.revents;

		result = try_connect(fd, addr);
		trace->recheck = result;
		if (result == 0 || result == EISCONN) {
			trace->by = "connect";
			result = 0;
			break;
		}
		if (result != EALREADY && result != EINPROGRESS) {
			trace->by = "connect";
			break;
		}

		if (pfd.revents & POLLOUT) {
			result = peek_state(fd);
			trace->peek = result;
			if (result != ENOTCONN) {
				trace->by = "peek";
				break;
			}
		}

		if (diag_now_ms() >= deadline) {
			trace->by = "deadline";
			result = ETIMEDOUT;
			break;
		}
		if (wait != NULL && !wait(since(begin), timeout_ms)) {
			trace->by = "cancel";
			result = ECANCELED;
			break;
		}
	}

	{
		socklen_t len = sizeof(trace->so_error);
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &trace->so_error, &len);
	}
	return result;
}

static int connect_blocking(int fd, const struct sockaddr_in *addr)
{
	return try_connect(fd, addr);
}

/*
 * Resolve, create and connect a TCP socket, logging each stage. Returns the
 * connected socket, or -1 with out describing the failed stage. A socket
 * whose connect failed is closed here.
 */
static int open_connected(const char *host, u16 port, u32 timeout_ms, bool blocking, net_wait_fn wait,
	net_result *out)
{
	u64 start;
	struct sockaddr_in addr;
	connect_trace trace = { 0, 0, 0, 0, 0, "first connect" };
	char raw[96];
	int fd;
	int err;

	if (!s_soc_ready) {
		fail(out, NET_STAGE_INIT, ENETDOWN, diag_now_ms());
		return -1;
	}

	if (!check_wifi(out) || !resolve(host, port, &addr, out)) {
		return -1;
	}

	start = diag_now_ms();
	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		fail(out, NET_STAGE_SOCKET, errno, start);
		return -1;
	}

	start = diag_now_ms();
	err = blocking ? connect_blocking(fd, &addr) : connect_bounded(fd, &addr, timeout_ms, wait, &trace);
	out->connect_ms = since(start);
	if (blocking) {
		snprintf(raw, sizeof(raw), "blocking");
	} else {
		snprintf(raw, sizeof(raw), "by %s, polls %d rev 0x%02x recheck %d peek %d so_error %d", trace.by,
			trace.polls, trace.revents, trace.recheck, trace.peek, trace.so_error);
	}
	if (err == 0) {
		diag_stage("connect", true, out->connect_ms, "%s:%u [%s]", out->peer, port, raw);
		return fd;
	}

	out->ok = false;
	out->failed_stage = NET_STAGE_CONNECT;
	out->error = err;
	diag_stage("connect", false, out->connect_ms, "%s [%s]", net_error_text(out), raw);

	/* Always tear the socket down, including after a failed or timed-out connect. */
	start = diag_now_ms();
	if (close(fd) != 0) {
		diag_stage("close", false, since(start), "%s", strerror(errno));
	} else {
		diag_stage("close", true, since(start), "fd %d", fd);
	}
	return -1;
}

bool net_tcp_probe(const char *host, u16 port, u32 timeout_ms, bool blocking, net_wait_fn wait, net_result *out)
{
	u64 total_start = diag_now_ms();
	u64 start;
	int fd;

	memset(out, 0, sizeof(*out));

	fd = open_connected(host, port, timeout_ms, blocking, wait, out);
	if (fd >= 0) {
		start = diag_now_ms();
		shutdown(fd, SHUT_RDWR);
		if (close(fd) != 0) {
			fail(out, NET_STAGE_CLOSE, errno, start);
		} else {
			diag_stage("close", true, since(start), "fd %d", fd);
			out->ok = true;
		}
	}

	out->total_ms = since(total_start);
	return out->ok;
}

int net_tcp_connect(const char *host, u16 port, u32 timeout_ms, net_wait_fn wait, net_result *out)
{
	u64 total_start = diag_now_ms();
	int fd;

	memset(out, 0, sizeof(*out));

	fd = open_connected(host, port, timeout_ms, false, wait, out);
	out->ok = fd >= 0;
	out->total_ms = since(total_start);
	return fd;
}
