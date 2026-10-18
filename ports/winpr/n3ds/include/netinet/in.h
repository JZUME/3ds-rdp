/*
 * 3DS compatibility header: IPv6 address types on top of libctru's
 * <netinet/in.h>.
 *
 * libctru declares AF_INET6 and sizes struct sockaddr_storage for
 * sockaddr_in6, but does not define the IPv6 structures. WinPR and FreeRDP
 * use them in address formatting and in getaddrinfo() result handling. The
 * layout here is the standard one (28 bytes), matching that sizing. The 3DS
 * stack only resolves and connects IPv4, so these are never filled in by
 * the system.
 */
#ifndef RDP3DS_COMPAT_NETINET_IN_H
#define RDP3DS_COMPAT_NETINET_IN_H

#include_next <netinet/in.h>

#include <stdint.h>

#ifndef INET6_ADDRSTRLEN
#define INET6_ADDRSTRLEN 46
#endif
#ifndef IPPROTO_IPV6
#define IPPROTO_IPV6 41
#endif
/* FreeRDP's listener (server side, unused by the client) sets it. */
#ifndef IPV6_V6ONLY
#define IPV6_V6ONLY 27
#endif

struct in6_addr
{
	uint8_t s6_addr[16];
};

struct sockaddr_in6
{
	sa_family_t sin6_family;
	in_port_t sin6_port;
	uint32_t sin6_flowinfo;
	struct in6_addr sin6_addr;
	uint32_t sin6_scope_id;
};

#endif
