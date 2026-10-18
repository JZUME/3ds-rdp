/*
 * 3DS compatibility header: service and protocol database entries on top of
 * libctru's <netdb.h>.
 *
 * The 3DS has no services or protocols database. WinPR wraps these calls in
 * its winsock layer, which FreeRDP does not use. The WinPR 3DS platform
 * module (n3ds_compat.c) implements them as lookups that always fail.
 */
#ifndef RDP3DS_COMPAT_NETDB_H
#define RDP3DS_COMPAT_NETDB_H

#include_next <netdb.h>

#ifdef __cplusplus
extern "C"
{
#endif

	struct servent
	{
		char* s_name;
		char** s_aliases;
		int s_port;
		char* s_proto;
	};

	struct protoent
	{
		char* p_name;
		char** p_aliases;
		int p_proto;
	};

	struct servent* getservbyname(const char* name, const char* proto);
	struct servent* getservbyport(int port, const char* proto);
	struct protoent* getprotobyname(const char* name);
	struct protoent* getprotobynumber(int proto);

#ifdef __cplusplus
}
#endif

#endif
