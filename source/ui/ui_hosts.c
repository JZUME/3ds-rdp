/*
 * The Hosts tab (T13): up to six connection profiles, touched to select,
 * and eight buttons:
 *
 *   New   Host    Port    User
 *   Size  Forget  Delete  Connect
 *
 * New asks for a host, then a user name (optional: without one it is asked
 * for at each connection). Forget drops the selected profile's saved
 * password if it has one (T19), and otherwise the saved certificate
 * decision for its host and port; Delete removes the profile, its saved
 * password, and its saved certificate if no other profile uses that host
 * and port. Both need a second touch to confirm. Changing a profile's
 * host, port or user name forgets its saved password too: it was saved
 * for those. Nothing here asks for a password.
 *
 * Up and Down select a profile, A connects to it (as Connect does) and B
 * cancels a Forget or Delete waiting for its second touch.
 *
 * While a connection runs the profiles cannot be changed: the tab shows
 * them greyed out.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "config/config_file.h"
#include "config/profiles.h"
#include "diag/diag.h"
#include "rdp/passwords.h"
#include "rdp/rdp.h"
#include "rdp/trust.h"
#include "ui/ui.h"
#include "ui_draw.h"
#include "ui_hosts.h"

#define ROW_H 18
#define LIST_Y 2   /* below the tab bar */
#define NOTE_Y (LIST_Y + PROFILE_MAX * ROW_H + 4)
#define BUTTON_Y (NOTE_Y + 14)
#define BUTTON_H 38
#define BUTTON_GAP 4
#define BUTTON_W 80
#define BUTTONS_PER_ROW 4

#define COLOR_BACK UI_RGB(24, 24, 24)
#define COLOR_ROW_ON UI_RGB(40, 56, 88)
#define COLOR_TEXT UI_RGB(240, 240, 240)
#define COLOR_DIM UI_RGB(140, 140, 140)
#define COLOR_OFF UI_RGB(90, 90, 90)
#define COLOR_SAVED UI_RGB(110, 190, 110)
#define COLOR_BUTTON UI_RGB(72, 72, 72)
#define COLOR_CONNECT UI_RGB(40, 110, 170)
#define COLOR_CONFIRM UI_RGB(210, 120, 30)

typedef enum {
	BUTTON_NEW,
	BUTTON_HOST,
	BUTTON_PORT,
	BUTTON_USER,
	BUTTON_SIZE,
	BUTTON_FORGET,
	BUTTON_DELETE,
	BUTTON_CONNECT,
	BUTTON_COUNT,
	BUTTON_NONE = BUTTON_COUNT,
} button;

static const char *const s_button_names[BUTTON_COUNT] = {
	"New", "Host", "Port", "User", "Size", "Forget", "Delete", "Connect",
};

static profile_list s_list;
static u32 s_generation;
static bool s_drawn_active;
/* A button that needs a second touch to confirm, or BUTTON_NONE. */
static button s_confirm = BUTTON_NONE;
static bool s_connect;
static char s_note[41];

static void changed(void)
{
	s_generation++;
}

static void note(const char *text)
{
	snprintf(s_note, sizeof(s_note), "%s", text);
	changed();
}

static profile *selected(void)
{
	return s_list.count > 0 ? &s_list.items[s_list.selected] : NULL;
}

static void save(void)
{
	if (!profile_list_save(&s_list, PROFILES_PATH)) {
		diag_logf("hosts: could not save %s", PROFILES_PATH);
		note("Could not save to the SD card");
	}
	/* The top screen shows the selected profile too. */
	if (!rdp_session_active()) {
		ui_top_draw();
	}
	changed();
}

void hosts_init(void)
{
	size_t skipped = 0;
	bool found = profile_list_load(&s_list, PROFILES_PATH, &skipped);

	if (found) {
		diag_logf("hosts: %lu profile%s%s", (unsigned long)s_list.count, s_list.count == 1 ? "" : "s",
			skipped ? ", invalid entries skipped" : "");
	}
	/* Saved passwords for profiles that are gone are dropped. */
	passwords_init(ui_settings()->passwords, &s_list);
}

/* Host, port and user name are what a saved password is bound to. */
static bool same_target(const profile *a, const profile *b)
{
	return a->port == b->port && strcmp(a->host, b->host) == 0 && strcmp(a->user, b->user) == 0;
}

/* p becomes edited: a saved password for the old host, port or user name is forgotten. */
static void apply_edit(profile *p, const profile *edited)
{
	if (!same_target(p, edited) && passwords_forget(p)) {
		note("Saved password forgotten");
	}
	*p = *edited;
	save();
}

/* --- System keyboard ----------------------------------------------------- */

static bool ask_text(const char *hint, const char *initial, char *out, size_t size, bool may_be_empty)
{
	SwkbdState kbd;
	SwkbdButton pressed;

	swkbdInit(&kbd, SWKBD_TYPE_WESTERN, 2, (int)size - 1);
	swkbdSetHintText(&kbd, hint);
	swkbdSetInitialText(&kbd, initial);
	swkbdSetValidation(&kbd, may_be_empty ? SWKBD_ANYTHING : SWKBD_NOTBLANK_NOTEMPTY, 0, 0);
	pressed = swkbdInputText(&kbd, out, size);
	/* The system keyboard drew over the lower screen. */
	ui_redraw();
	return pressed == SWKBD_BUTTON_CONFIRM;
}

static bool ask_host(profile *p)
{
	char buf[PROFILE_HOST_MAX];
	char *host;

	if (!ask_text("Host name or IPv4 address", p->host, buf, sizeof(buf), false)) {
		return false;
	}
	host = config_trim(buf);
	if (!config_host_valid(host, sizeof(p->host))) {
		note("Not a host name or IPv4 address");
		return false;
	}
	snprintf(p->host, sizeof(p->host), "%s", host);
	return true;
}

static bool ask_user(profile *p)
{
	char buf[PROFILE_USER_MAX];
	char *user;

	if (!ask_text("User (empty: ask each time)", p->user, buf, sizeof(buf), true)) {
		return false;
	}
	user = config_trim(buf);
	if (!profile_user_valid(user)) {
		note("That user name cannot be saved");
		return false;
	}
	snprintf(p->user, sizeof(p->user), "%s", user);
	return true;
}

static bool ask_port(profile *p)
{
	SwkbdState kbd;
	SwkbdButton pressed;
	char buf[8];
	char initial[8];
	char *end;
	unsigned long port;

	snprintf(initial, sizeof(initial), "%u", p->port);
	swkbdInit(&kbd, SWKBD_TYPE_NUMPAD, 2, 5);
	swkbdSetInitialText(&kbd, initial);
	swkbdSetValidation(&kbd, SWKBD_NOTEMPTY, 0, 0);
	pressed = swkbdInputText(&kbd, buf, sizeof(buf));
	ui_redraw();
	if (pressed != SWKBD_BUTTON_CONFIRM) {
		return false;
	}
	port = strtoul(buf, &end, 10);
	if (end == buf || *end != '\0' || port < 1 || port > 65535) {
		note("The port must be 1 to 65535");
		return false;
	}
	p->port = (u16)port;
	return true;
}

/* --- Actions --------------------------------------------------------------- */

static void add_profile(void)
{
	profile p;

	if (s_list.count >= PROFILE_MAX) {
		note("Six profiles at most: delete one first");
		return;
	}
	profile_defaults(&p);
	if (!ask_host(&p)) {
		return;
	}
	/* The user name is optional: a cancel keeps it empty. */
	ask_user(&p);
	if (profile_list_add(&s_list, &p)) {
		diag_logf("hosts: added %s:%u", p.host, p.port);
		note("Profile added");
		save();
	}
}

/* Is host:port used by any profile other than index? */
static bool target_shared(size_t index, const char *host, u16 port)
{
	for (size_t i = 0; i < s_list.count; i++) {
		if (i != index && s_list.items[i].port == port && strcasecmp(s_list.items[i].host, host) == 0) {
			return true;
		}
	}
	return false;
}

static void forget(const profile *p)
{
	char fp[RDP_FINGERPRINT_MAX];

	/* The password first: a second Forget then drops the certificate. */
	if (passwords_saved(p)) {
		note(passwords_forget(p) ? "Password forgotten" : "Could not save to the SD card");
		return;
	}
	if (rdp_trust_lookup(p->host, p->port, fp, sizeof(fp)) == RDP_TRUST_NONE) {
		note("No certificate known for this host");
		return;
	}
	if (rdp_trust_forget(p->host, p->port)) {
		diag_logf("hosts: certificate for %s:%u forgotten", p->host, p->port);
		note("Certificate forgotten");
	} else {
		note("Could not save to the SD card");
	}
}

static void delete_profile(void)
{
	size_t index = s_list.selected;
	profile p = s_list.items[index];

	passwords_forget(&p);
	profile_list_remove(&s_list, index);
	if (!target_shared(SIZE_MAX, p.host, p.port) && rdp_trust_forget(p.host, p.port)) {
		diag_logf("hosts: certificate for %s:%u forgotten with its profile", p.host, p.port);
	}
	diag_logf("hosts: deleted %s:%u", p.host, p.port);
	note("Profile deleted");
	save();
}

static bool needs_confirm(button b)
{
	return b == BUTTON_FORGET || b == BUTTON_DELETE;
}

static void press(button b)
{
	profile *p = selected();
	profile edited;

	if (rdp_session_active()) {
		note("Connected: disconnect first (START)");
		return;
	}
	if (b != BUTTON_NEW && p == NULL) {
		note("No profile yet: touch New");
		return;
	}
	if (needs_confirm(b) && s_confirm != b) {
		s_confirm = b;
		note(b == BUTTON_DELETE ? "Touch Delete again to delete"
					: (passwords_saved(p) ? "Touch Forget again: the password" : "Touch Forget again: the certificate"));
		return;
	}
	s_confirm = BUTTON_NONE;
	s_note[0] = '\0';
	changed();

	switch (b) {
	case BUTTON_NEW:
		add_profile();
		break;
	case BUTTON_HOST:
	case BUTTON_PORT:
	case BUTTON_USER:
		edited = *p;
		if ((b == BUTTON_HOST && ask_host(&edited)) || (b == BUTTON_PORT && ask_port(&edited)) ||
			(b == BUTTON_USER && ask_user(&edited))) {
			apply_edit(p, &edited);
		}
		break;
	case BUTTON_SIZE:
		profile_cycle_size(p, 1);
		save();
		break;
	case BUTTON_FORGET:
		forget(p);
		break;
	case BUTTON_DELETE:
		delete_profile();
		break;
	case BUTTON_CONNECT:
		s_connect = true;
		break;
	default:
		break;
	}
}

/* --- Drawing and touch ----------------------------------------------------- */

static void button_rect(button b, int top, int *x0, int *y0, int *x1, int *y1)
{
	int col = (int)b % BUTTONS_PER_ROW;
	int line = (int)b / BUTTONS_PER_ROW;

	*x0 = col * BUTTON_W + BUTTON_GAP / 2;
	*x1 = (col + 1) * BUTTON_W - BUTTON_GAP / 2;
	*y0 = top + BUTTON_Y + line * (BUTTON_H + BUTTON_GAP);
	*y1 = *y0 + BUTTON_H;
}

void hosts_draw(u16 *fb, int top)
{
	bool active = rdp_session_active();
	char text[48];
	char fp[RDP_FINGERPRINT_MAX];

	s_drawn_active = active;
	ui_fill(fb, 0, top, UI_W, UI_H, COLOR_BACK);

	if (s_list.count == 0) {
		ui_text(fb, 8, top + LIST_Y + 8, UI_W, "No connection profiles yet.", COLOR_TEXT);
		ui_text(fb, 8, top + LIST_Y + 20, UI_W, "Touch New to add one.", COLOR_DIM);
	}
	for (size_t i = 0; i < s_list.count; i++) {
		const profile *p = &s_list.items[i];
		int y = top + LIST_Y + (int)i * ROW_H;
		bool on = i == s_list.selected;
		rdp_trust_kind kind = rdp_trust_lookup(p->host, p->port, fp, sizeof(fp));

		if (on) {
			ui_fill(fb, 0, y, UI_W, y + ROW_H - 1, COLOR_ROW_ON);
		}
		snprintf(text, sizeof(text), "%s%s%s:%u", p->user, p->user[0] ? " @ " : "", p->host, p->port);
		ui_text(fb, 4, y + 1, UI_W - 4, text, active ? COLOR_DIM : COLOR_TEXT);
		snprintf(text, sizeof(text), "%s  %s", ui_profile_size_name(p), p->user[0] ? "" : "user asked");
		ui_text(fb, 12, y + 10, UI_W - 4, text, COLOR_DIM);
		if (passwords_saved(p)) {
			ui_text(fb, 12 + ui_text_width(text), y + 10, UI_W - 4, "pw saved", COLOR_SAVED);
		}
		if (kind != RDP_TRUST_NONE) {
			const char *what = kind == RDP_TRUST_SAVED ? "cert saved" : "cert this run";

			ui_text(fb, UI_W - 4 - ui_text_width(what), y + 10, UI_W, what, COLOR_SAVED);
		}
	}

	ui_text(fb, 4, top + NOTE_Y, UI_W, active ? "Connected: profiles are locked" : s_note,
		active ? COLOR_DIM : COLOR_TEXT);

	for (int b = 0; b < BUTTON_COUNT; b++) {
		int x0, y0, x1, y1;
		bool usable = !active && (b == BUTTON_NEW || s_list.count > 0);
		u16 color = b == (int)s_confirm ? COLOR_CONFIRM : (b == BUTTON_CONNECT ? COLOR_CONNECT : COLOR_BUTTON);

		button_rect((button)b, top, &x0, &y0, &x1, &y1);
		ui_fill(fb, x0, y0, x1, y1, usable ? color : COLOR_BACK);
		ui_text_centred(fb, x0, y0, x1, y1, s_button_names[b], usable ? COLOR_TEXT : COLOR_OFF);
	}
}

void hosts_touch(int x, int y, int top)
{
	button hit = BUTTON_NONE;

	for (int b = 0; b < BUTTON_COUNT; b++) {
		int x0, y0, x1, y1;

		button_rect((button)b, top, &x0, &y0, &x1, &y1);
		if (x >= x0 && x < x1 && y >= y0 && y < y1) {
			hit = (button)b;
		}
	}
	if (hit != BUTTON_NONE) {
		press(hit);
		return;
	}

	/* Anywhere else cancels a confirmation; a profile row selects it. */
	if (s_confirm != BUTTON_NONE) {
		s_confirm = BUTTON_NONE;
		s_note[0] = '\0';
		changed();
	}
	if (y >= top + LIST_Y && y < top + LIST_Y + PROFILE_MAX * ROW_H && !rdp_session_active()) {
		size_t index = (size_t)((y - top - LIST_Y) / ROW_H);

		if (index < s_list.count && index != s_list.selected) {
			s_list.selected = index;
			save();
		}
	}
}

void hosts_buttons(u32 down)
{
	if (down & (KEY_DUP | KEY_DDOWN)) {
		/* Down to the next profile, as the list shows them. */
		ui_profile_step((down & KEY_DDOWN) ? 1 : -1);
	} else if (down & KEY_A) {
		press(BUTTON_CONNECT);
	} else if ((down & KEY_B) && s_confirm != BUTTON_NONE) {
		s_confirm = BUTTON_NONE;
		s_note[0] = '\0';
		changed();
	}
}

u32 hosts_generation(void)
{
	return s_generation * 2 + (rdp_session_active() != s_drawn_active ? 1 : 0);
}

/* --- Public (ui/ui.h) -------------------------------------------------------- */

const profile *ui_profile(void)
{
	return selected();
}

size_t ui_profile_index(void)
{
	return s_list.selected;
}

size_t ui_profile_count(void)
{
	return s_list.count;
}

void ui_profile_step(int step)
{
	if (s_list.count < 2 || rdp_session_active()) {
		return;
	}
	s_list.selected = (s_list.selected + s_list.count + (step < 0 ? s_list.count - 1 : 1)) % s_list.count;
	s_confirm = BUTTON_NONE;
	save();
}

void ui_profile_edit_host(void)
{
	profile *p = selected();
	profile edited;

	if (rdp_session_active()) {
		return;
	}
	if (p == NULL) {
		add_profile();
		return;
	}
	edited = *p;
	if (ask_host(&edited)) {
		apply_edit(p, &edited);
		diag_logf("host set to %s", p->host);
	}
}

void ui_profile_edit_port(void)
{
	profile *p = selected();
	profile edited;

	if (rdp_session_active() || p == NULL) {
		return;
	}
	edited = *p;
	if (ask_port(&edited)) {
		apply_edit(p, &edited);
		diag_logf("port set to %u", p->port);
	}
}

bool ui_connect_requested(void)
{
	bool requested = s_connect;

	s_connect = false;
	return requested;
}
