/*
 * 3DS compatibility header: terminal attributes.
 *
 * newlib's <termios.h> only includes <sys/termios.h>, which devkitARM does
 * not ship. FreeRDP's passphrase prompt (libfreerdp/utils/passphrase.c) and
 * its POSIX signal handler include <termios.h> unconditionally. The 3DS has
 * no terminal, and the client never prompts on one: tcgetattr() and
 * tcsetattr() always fail with ENOTTY, and cfmakeraw() only clears the
 * echo and canonical flags (n3ds_compat.c).
 */
#ifndef RDP3DS_COMPAT_SYS_TERMIOS_H
#define RDP3DS_COMPAT_SYS_TERMIOS_H

#ifdef __cplusplus
extern "C"
{
#endif

	typedef unsigned int tcflag_t;
	typedef unsigned char cc_t;
	typedef unsigned int speed_t;

#define NCCS 32

	struct termios
	{
		tcflag_t c_iflag;
		tcflag_t c_oflag;
		tcflag_t c_cflag;
		tcflag_t c_lflag;
		cc_t c_cc[NCCS];
	};

/* c_lflag */
#define ISIG 0000001
#define ICANON 0000002
#define ECHO 0000010
#define ECHOE 0000020
#define ECHOK 0000040
#define ECHONL 0000100

/* tcsetattr() actions */
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2

	int tcgetattr(int fd, struct termios* termios_p);
	int tcsetattr(int fd, int optional_actions, const struct termios* termios_p);
	void cfmakeraw(struct termios* termios_p);

#ifdef __cplusplus
}
#endif

#endif
