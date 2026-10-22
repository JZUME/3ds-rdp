#ifndef DIAG_HOST_3DS_H
#define DIAG_HOST_3DS_H

/*
 * Host stand-in for the little of libctru that diag.c uses
 * (tests/diag-host): the integer types, the lock, the system tick and the
 * current thread. diag_test.c implements the functions.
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

#define SYSCLOCK_ARM11 268111856ULL

typedef int LightLock;
void LightLock_Init(LightLock *lock);
void LightLock_Lock(LightLock *lock);
void LightLock_Unlock(LightLock *lock);

typedef struct Thread_tag *Thread;
Thread threadGetCurrent(void);

u64 svcGetSystemTick(void);
u32 linearSpaceFree(void);

#endif
