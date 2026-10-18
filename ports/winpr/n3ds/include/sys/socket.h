/*
 * 3DS compatibility header: socket options on top of libctru's
 * <sys/socket.h>.
 *
 * libctru's SOL_SOCKET option values follow the BSD numbering (SO_REUSEADDR
 * 0x0004, SO_LINGER 0x0080, ...) but leave out SO_KEEPALIVE, which
 * FreeRDP's TCP setup uses. It gets the BSD value here. Whether the SOC
 * service honours it is not known; FreeRDP only logs a warning when
 * setsockopt() rejects it.
 */
#ifndef RDP3DS_COMPAT_SYS_SOCKET_H
#define RDP3DS_COMPAT_SYS_SOCKET_H

#include_next <sys/socket.h>

#ifndef SO_KEEPALIVE
#define SO_KEEPALIVE 0x0008
#endif

#endif
