# Lower-screen PC keyboard (T12)

**Status:** The 320 × 240 lower screen now has two tabs, picked by touching the tab bar: **Keyboard**, the default, a PC keyboard in the US ANSI layout, and **Logs**, the T08 session panel and diagnostics log. The keyboard sends scancode key-down and key-up events through RDP, with sticky Shift, Ctrl, Alt and Win. The keyboard code was compiled and exercised on Linux against a stand-in for libctru (layout, modifier states, repeats, release on slide-off, tab switch and disable); it has not run on hardware yet, and the devkitARM and FreeRDP builds are left to CI.
**Date:** 20 October 2026
**Issue:** [T12](https://github.com/soup-bowl/3ds-rdp/issues/12)
**Scope:** The keyboard, its modifier behaviour and key release, and the tabs it needs to share the lower screen with the log. The trackpad and direct-touch pointer (T10, T11) will be further tabs.

## Tabs

Since T11 the tab bar has four tabs, **Keys** (this keyboard, renamed to fit), **Pad**, **Touch** and **Logs**, and shows the modifiers as initials when their names do not fit: see [touch-3ds.md](touch-3ds.md). T13 adds **Hosts**, with the connection profiles ([profiles-3ds.md](profiles-3ds.md)). The tabs now depend on the mode: while choosing a host the bar shows **Hosts** (the app starts on it) and **Logs**; from the start of a connection until it is closed, **Keys**, **Pad**, **Touch** and **Logs**, starting on **Keys**.

| Tab | Shows | Notes |
| --- | --- | --- |
| **Keyboard** | The keyboard | Keys reach the host only while the desktop is on the top screen; otherwise the tab bar says `no desktop` and the labels are grey. The **Fn**/**abc** page key still works |
| **Logs** | The session panel and the diag log, as in T08 | Three rows shorter than before: the tab bar takes the top 24 pixels |

The tab bar also shows the modifiers that are down, in both tabs: blue for latched, orange for locked.

While the Keyboard tab is shown, the panel and the log keep printing into an off-screen copy of the lower screen (`platform_bottom_console_hidden()`), so nothing is lost: the Logs tab puts it back, whole and up to date. The keyboard is drawn straight into the RGB565 framebuffer with the console's 8 × 8 font, and only when something on it changes (a key pressed or released, a modifier, the page).

## Layout

Two pages of five rows, each row 15 letter keys wide (a letter key is about 21 × 43 pixels).

**abc** (the main block, US ANSI):

| Row | Keys |
| --- | --- |
| 1 | Esc, 1 to 0, -, =, Backspace |
| 2 | Tab, Q to P, [, ], \ |
| 3 | Caps Lock, A to L, ;, ', Enter |
| 4 | Shift, Z to M, ,, ., /, Shift |
| 5 | **Fn** (page), Ctrl, Win, Alt, Space, ` |

**Fn** (function and navigation):

| Row | Keys |
| --- | --- |
| 1 | F1 to F6 |
| 2 | F7 to F12 |
| 3 | Insert, Home, Page Up, Print Screen, Menu |
| 4 | Delete, End, Page Down, ↑, Esc |
| 5 | **abc** (page), Ctrl, Win, Alt, ←, ↓, → |

Insert/Delete, Home/End and Page Up/Page Down sit in the same columns as on a PC, and ↑ is over ↓. With Shift down, the labels on the abc page change to the shifted characters (`!`, `@`, `A`, ...). The keyboard does not know whether Caps Lock is on at the host, so the labels do not follow it.

Not on the keyboard: the numeric keypad, Num Lock, Scroll Lock, Pause/Break, right-hand Ctrl/Alt/Win (both Shift keys send left Shift) and the extra key of ISO keyboards. The D-pad still sends arrow keys and **X** still types Unicode text with the system keyboard (T08).

## Keys

- **Down** when touched, **up** when the stylus lifts. Held, a key repeats after 500 ms every 50 ms, like the D-pad.
- **Touch cancellation:** sliding more than 6 pixels off the key sends its key-up; sliding onto another key does not press it. A release the main loop never sees (the HOME Menu) is treated as a lift on the next frame.
- **Scancodes:** each key sends its scan code set 1 code, with FreeRDP's extended flag (0x100) for the navigation keys, arrows, Win, Menu and Print Screen (`rdp_input_scancode()`). Keys go through the T08 input queue, so they reach the host in order with the D-pad keys, clicks and pointer moves.

### Modifiers

Shift, Ctrl, Alt and Win are sticky:

| State | Reached by | On the host |
| --- | --- | --- |
| Off | | Up |
| **Latched** (blue) | One touch | Down now, up after the next key, click (**A**/**B** released) or D-pad key |
| **Locked** (orange) | A second touch | Down until a third touch |

So Ctrl, then C, is Ctrl+C, and Ctrl stays latched only for that key. Shift touched twice is Shift held for a run of capitals or a Shift+click selection. Latched Ctrl then **A** is a Ctrl+click. A modifier on its own (Win to open the Start menu, Alt to reach a menu bar) is three touches: down, locked, up. The modifier is sent down at the first touch, not with the next key, so the host sees it held for clicks and D-pad keys too.

## Release

| When | What is released |
| --- | --- |
| Stylus lifted or slid off the key | That key; then the latched modifiers |
| Switching to the Logs tab | The key held, if any. Modifiers keep their state, and stay down on the host: a locked Ctrl still applies to clicks and D-pad keys while the log is shown |
| **SELECT** (status screen), **X** (system keyboard), session end | The key held and every modifier, latched or locked. The system keyboard sends Unicode text, which must not arrive with Ctrl or Shift held |

## Keyboard layout of the host

The client tells the host its keyboard is US English (`KeyboardLayout` 0x0409, since T06) and sends scancodes, which name a key's place, not a character. Windows turns them into characters with the session's layout. With an English (United States) layout every key types what its label says. With another layout the keys type what that layout puts in the same place: on English (United Kingdom), Shift+2 is `"` and Shift+' is `@`; on AZERTY or QWERTZ, letters move too. This is the behaviour of a physical US keyboard on such a host. Other layouts would need their own pages and are not planned for now; for text in any language, **X** sends Unicode instead, which does not depend on the layout.

## Code

| File | What |
| --- | --- |
| `source/ui/ui.c` | Tabs, touch dispatch, redraw; `ui_keyboard_enable()` (`ui_input_enable()` since T11) and `ui_keyboard_used()` for `rdp_view.c` |
| `source/ui/ui_keyboard.c` | The two pages, the modifier states, key repeat and release |
| `source/ui/ui_draw.c` | Rectangles and 8 × 8 text in the rotated lower framebuffer |
| `source/platform/platform.c` | The tab bar's rows above the console windows; the off-screen console buffer |
| `source/rdp/rdp_input.c` | `rdp_input_scancode()`: any scancode into the T08 queue |

The keyboard is in both builds; in a plain `make` (no FreeRDP) it stays at `no desktop`.

## Hardware test procedure

1. Build with `scripts/freerdp-3ds-build.sh` (or download the `freerdp-3ds` CI artifact) and copy `3ds-rdp.3dsx` to `sdmc:/3ds/`. Use the Windows host from T08 with the English (United States) keyboard layout.
2. Start the app. The lower screen should show the keyboard with `no desktop`. Touch **Logs**: the log should be there, including the lines printed while the keyboard was shown. Touch **Keyboard**.
3. Connect as in T08. When the desktop appears, `no desktop` goes and the labels turn white.
4. **Text:** open Notepad (Win, three touches, then type `notepad` and Enter). Type `Hello, World! 1+2=3 (a_b) "x" <y> ~ \ | ;:` and check every character.
5. **Shift/Ctrl/Alt:** select a word with latched Shift and the D-pad (Shift once, then →: only one character is selected; Shift twice, then → several times, then Shift again). Ctrl+A, Ctrl+C, then End, Enter and Ctrl+V. Alt, then F (or Alt three times) to open the File menu, Esc to close it.
6. **Keys:** Tab and Shift+Tab in a dialog; Backspace and Delete held (repeat, and it stops when the stylus lifts); Home, End, Page Up, Page Down, the arrows; F1 (help) or F5; Insert; Print Screen and Menu.
7. **Shortcut:** Ctrl+Alt+End (the RDP way to reach the Ctrl+Alt+Delete screen) or Alt+Tab with two windows; Win+E opens File Explorer.
8. **Release:** hold Backspace and slide off the key: deleting stops. Hold a letter and touch nothing else, then press **SELECT**: no key is left repeating on the host. Lock Ctrl, switch to **Logs**, click a file in Explorer (Ctrl+click still adds to the selection), switch back: Ctrl is still locked. Press **SELECT** and back: Ctrl is off. Lock Shift and type with **X**: the text is not all capitals.
9. **START** to disconnect, then copy `diag.log` and check it has no typed keys (only `ui: Keyboard tab` and `ui: Logs tab` lines).

## Hardware results

Not yet run.
