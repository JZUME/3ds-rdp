#ifndef VIEW_HOST_3DS_H
#define VIEW_HOST_3DS_H

/*
 * Host stand-in for the parts of libctru that rdp_view.c uses, so the view
 * builds and runs on Linux (tests/view-host). Only declarations; view_test.c
 * implements the functions.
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

#define BIT(n) (1U << (n))
#define KEY_A BIT(0)
#define KEY_B BIT(1)
#define KEY_SELECT BIT(2)
#define KEY_START BIT(3)
#define KEY_DRIGHT BIT(4)
#define KEY_DLEFT BIT(5)
#define KEY_DUP BIT(6)
#define KEY_DDOWN BIT(7)
#define KEY_R BIT(8)
#define KEY_L BIT(9)
#define KEY_ZL BIT(14)
#define KEY_ZR BIT(15)
#define KEY_X BIT(10)
#define KEY_Y BIT(11)

typedef struct {
	s16 dx;
	s16 dy;
} circlePosition;
void hidCircleRead(circlePosition *pos);

typedef enum { GFX_TOP = 0, GFX_BOTTOM = 1 } gfxScreen_t;
typedef enum { GFX_LEFT = 0, GFX_RIGHT = 1 } gfx3dSide_t;
typedef enum { GSP_RGBA8_OES = 0, GSP_BGR8_OES = 1, GSP_RGB565_OES = 2 } GSPGPU_FramebufferFormat;
u8 *gfxGetFramebuffer(gfxScreen_t screen, gfx3dSide_t side, u16 *width, u16 *height);
GSPGPU_FramebufferFormat gfxGetScreenFormat(gfxScreen_t screen);

void consoleClear(void);

typedef enum { APTHOOK_ONSUSPEND, APTHOOK_ONRESTORE, APTHOOK_ONSLEEP, APTHOOK_ONWAKEUP, APTHOOK_ONEXIT } APT_HookType;
typedef void (*aptHookFn)(APT_HookType hook, void *param);
typedef struct tag_aptHookCookie {
	struct tag_aptHookCookie *next;
	aptHookFn callback;
	void *param;
} aptHookCookie;
void aptHook(aptHookCookie *cookie, aptHookFn callback, void *param);

typedef struct {
	int type;
} SwkbdState;
typedef enum { SWKBD_TYPE_NORMAL = 0 } SwkbdType;
typedef enum { SWKBD_BUTTON_LEFT = 0, SWKBD_BUTTON_MIDDLE, SWKBD_BUTTON_RIGHT, SWKBD_BUTTON_CONFIRM = SWKBD_BUTTON_RIGHT, SWKBD_BUTTON_NONE } SwkbdButton;
#define SWKBD_MULTILINE BIT(3)
void swkbdInit(SwkbdState *swkbd, SwkbdType type, int numButtons, int maxTextLength);
void swkbdSetHintText(SwkbdState *swkbd, const char *text);
void swkbdSetFeatures(SwkbdState *swkbd, u32 features);
SwkbdButton swkbdInputText(SwkbdState *swkbd, char *buf, size_t bufsize);

#endif
