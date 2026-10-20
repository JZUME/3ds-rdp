#ifndef CONFIG_HOST_3DS_H
#define CONFIG_HOST_3DS_H

/*
 * Host stand-in for the little of libctru that the profile and certificate
 * code uses (tests/config-host): the integer types and LightLock. The test
 * is single-threaded, so the lock only checks that it is balanced.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int16_t s16;
typedef int32_t s32;

typedef int LightLock;

static inline void LightLock_Init(LightLock *lock)
{
	*lock = 0;
}

void LightLock_Lock(LightLock *lock);
void LightLock_Unlock(LightLock *lock);

#endif
