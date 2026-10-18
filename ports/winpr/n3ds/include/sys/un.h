/*
 * 3DS compatibility header: Unix-domain socket address.
 *
 * The 3DS SOC service only implements AF_INET (and declares AF_INET6), so
 * libctru ships no <sys/un.h>. WinPR and FreeRDP include it unconditionally
 * for named pipes and local-socket connections, none of which the 3DS client
 * uses. This header lets that code compile; socket(AF_UNIX, ...) is rejected
 * by the SOC service at run time, so those paths fail cleanly instead.
 *
 * Note that libctru's struct sockaddr_storage (28 bytes) is smaller than
 * struct sockaddr_un. Never store one inside the other.
 */
#ifndef RDP3DS_COMPAT_SYS_UN_H
#define RDP3DS_COMPAT_SYS_UN_H

#include <sys/socket.h>

#ifndef AF_UNIX
#define AF_UNIX 1
#endif
#ifndef PF_UNIX
#define PF_UNIX AF_UNIX
#endif
#ifndef AF_LOCAL
#define AF_LOCAL AF_UNIX
#endif
#ifndef PF_LOCAL
#define PF_LOCAL AF_UNIX
#endif

struct sockaddr_un
{
	sa_family_t sun_family;
	char sun_path[108];
};

#endif
