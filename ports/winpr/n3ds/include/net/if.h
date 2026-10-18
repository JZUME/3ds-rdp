/*
 * 3DS compatibility header: network interface names.
 *
 * libctru ships no <net/if.h>. FreeRDP's TCP and listener code include it
 * unconditionally but the client path calls nothing from it. The SOC
 * service has no interface ioctls, so only the size constant is provided.
 */
#ifndef RDP3DS_COMPAT_NET_IF_H
#define RDP3DS_COMPAT_NET_IF_H

#ifndef IF_NAMESIZE
#define IF_NAMESIZE 16
#endif
#ifndef IFNAMSIZ
#define IFNAMSIZ IF_NAMESIZE
#endif

#endif
