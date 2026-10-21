#ifndef CONFIG_CONFIG_FILE_H
#define CONFIG_CONFIG_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/*
 * Small text files on the SD card (T13): the connection profiles and the
 * saved certificate decisions. Read line by line; written whole, through
 * a temporary file, so that a crash or a pulled SD card leaves the old
 * file or the new one, never half of one.
 *
 * No function here is given a password: neither file has a place for one.
 */

/* Strip leading and trailing white space in place. */
char *config_trim(char *text);

/*
 * Open path for reading. If it is missing but path.tmp is there, a save
 * stopped between removing the old file and renaming the new one: read
 * that instead. NULL if neither exists.
 */
FILE *config_open_read(const char *path);

/*
 * Write text to path.tmp, then put it in place of path. The 3DS's FAT
 * driver will not rename onto an existing file, so the old one is removed
 * first when it has to be. False, with path untouched, if the write fails.
 */
bool config_write_atomic(const char *path, const char *text, size_t length);

/*
 * A host name or IPv4 address as the app accepts one: 1 to max - 1
 * characters of letters, digits, '.', '-' and '_'. Anything else (spaces,
 * '/', '|', '=', a newline) is refused before it reaches a file or FreeRDP.
 */
bool config_host_valid(const char *host, size_t max);

#endif
