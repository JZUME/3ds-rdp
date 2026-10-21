/*
 * AVC420 capture client (T16), for Linux.
 *
 * A FreeRDP client with the graphics pipeline that decodes like any other
 * (FreeRDP's GDI, H.264 through FFmpeg) and records every surface command the
 * host sends, one file a command, in the format of FreeRDP's GFX frame dump
 * (libfreerdp/gdi/gfx.c, dump_cmd()) plus three lines of its own:
 *
 *   t_us: microseconds from connecting to the command reaching the GDI
 *   decode_us: microseconds FreeRDP's GDI took over it (decode, colour
 *              conversion, the copy into the surface): the desktop reference
 *   status: the GDI's result, 0 for success
 *
 * scripts/avc420-extract.py reads the directory. FreeRDP's own Sample client
 * cannot be used: it turns client decoding off, so the GDI never sees a
 * surface command. The arguments are FreeRDP's command line, for example
 *
 *   avc420-capture /v:host /u:user /gfx:AVC420 /size:800x480 /cert:tofu
 *
 * The password is asked for on the terminal when /p is not given; it is never
 * written. AVC420_CAPTURE_DIR is where the files go (default ./avc420-capture,
 * which must not exist yet); AVC420_CAPTURE_SECONDS ends the session after
 * that many seconds (default: run until the host disconnects or Ctrl-C).
 */

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <freerdp/channels/channels.h>
#include <freerdp/channels/rdpgfx.h>
#include <freerdp/client.h>
#include <freerdp/client/channels.h>
#include <freerdp/client/cmdline.h>
#include <freerdp/client/rdpgfx.h>
#include <freerdp/crypto/crypto.h>
#include <freerdp/event.h>
#include <freerdp/freerdp.h>
#include <freerdp/gdi/gdi.h>
#include <winpr/synch.h>

typedef struct {
	rdpClientContext common;
} capture_context;

static const char *s_dir;
static uint64_t s_start_us;
static uint64_t s_seq;
static uint32_t s_frame_id;
static uint64_t s_counts[3]; /* commands, AVC420 commands, files not written */
static RdpgfxClientContext *s_gfx;
static pcRdpgfxSurfaceCommand s_gdi_surface_command;
static pcRdpgfxStartFrame s_gdi_start_frame;

static uint64_t now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static void write_command(const RDPGFX_SURFACE_COMMAND *cmd, uint64_t t_us, uint64_t decode_us, UINT status)
{
	char path[1024];
	char *data;
	FILE *file;

	snprintf(path, sizeof(path), "%s/%08" PRIx64 ".raw", s_dir, s_seq++);
	file = fopen(path, "w");
	if (file == NULL) {
		s_counts[2]++;
		return;
	}
	fprintf(file, "frameid: %" PRIu32 "\n", s_frame_id);
	fprintf(file, "surfaceId: %" PRIu32 "\n", cmd->surfaceId);
	fprintf(file, "codecId: %" PRIu32 "\n", cmd->codecId);
	fprintf(file, "contextId: %" PRIu32 "\n", cmd->contextId);
	fprintf(file, "format: %" PRIu32 "\n", cmd->format);
	fprintf(file, "left: %" PRIu32 "\n", cmd->left);
	fprintf(file, "top: %" PRIu32 "\n", cmd->top);
	fprintf(file, "right: %" PRIu32 "\n", cmd->right);
	fprintf(file, "bottom: %" PRIu32 "\n", cmd->bottom);
	fprintf(file, "width: %" PRIu32 "\n", cmd->width);
	fprintf(file, "height: %" PRIu32 "\n", cmd->height);
	fprintf(file, "length: %" PRIu32 "\n", cmd->length);
	fprintf(file, "t_us: %" PRIu64 "\n", t_us);
	fprintf(file, "decode_us: %" PRIu64 "\n", decode_us);
	fprintf(file, "status: %u\n", status);
	data = crypto_base64_encode_ex(cmd->data, cmd->length, FALSE);
	fprintf(file, "data: %s\n", data != NULL ? data : "");
	free(data);
	if (fclose(file) != 0) {
		s_counts[2]++;
	}
}

static UINT capture_start_frame(RdpgfxClientContext *context, const RDPGFX_START_FRAME_PDU *start)
{
	s_frame_id = start->frameId;
	return s_gdi_start_frame(context, start);
}

static UINT capture_surface_command(RdpgfxClientContext *context, const RDPGFX_SURFACE_COMMAND *cmd)
{
	uint64_t t0 = now_us();
	UINT status = s_gdi_surface_command(context, cmd);
	uint64_t t1 = now_us();

	s_counts[0]++;
	if (cmd->codecId == RDPGFX_CODECID_AVC420) {
		s_counts[1]++;
	}
	write_command(cmd, t0 - s_start_us, t1 - t0, status);
	return status;
}

static void on_channel_connected(void *context, const ChannelConnectedEventArgs *e)
{
	/* FreeRDP's handler sets up the GDI's graphics pipeline callbacks; ours go round them. */
	freerdp_client_OnChannelConnectedEventHandler(context, e);
	if (strcmp(e->name, RDPGFX_DVC_CHANNEL_NAME) == 0) {
		s_gfx = (RdpgfxClientContext *)e->pInterface;
		s_gdi_surface_command = s_gfx->SurfaceCommand;
		s_gdi_start_frame = s_gfx->StartFrame;
		s_gfx->SurfaceCommand = capture_surface_command;
		s_gfx->StartFrame = capture_start_frame;
	}
}

static void on_channel_disconnected(void *context, const ChannelDisconnectedEventArgs *e)
{
	if (strcmp(e->name, RDPGFX_DVC_CHANNEL_NAME) == 0 && s_gfx != NULL) {
		s_gfx->SurfaceCommand = s_gdi_surface_command;
		s_gfx->StartFrame = s_gdi_start_frame;
		s_gfx = NULL;
	}
	freerdp_client_OnChannelDisconnectedEventHandler(context, e);
}

static BOOL capture_pre_connect(freerdp *instance)
{
	rdpContext *context = instance->context;

	s_start_us = now_us();
	return PubSub_SubscribeChannelConnected(context->pubSub, on_channel_connected) >= 0 &&
		PubSub_SubscribeChannelDisconnected(context->pubSub, on_channel_disconnected) >= 0;
}

static BOOL capture_desktop_resize(rdpContext *context)
{
	rdpSettings *settings = context->settings;

	return gdi_resize(context->gdi, freerdp_settings_get_uint32(settings, FreeRDP_DesktopWidth),
		freerdp_settings_get_uint32(settings, FreeRDP_DesktopHeight));
}

static BOOL capture_post_connect(freerdp *instance)
{
	if (!gdi_init(instance, PIXEL_FORMAT_XRGB32)) {
		return FALSE;
	}
	/* The graphics pipeline's Reset Graphics PDU resizes the desktop through this. */
	instance->context->update->DesktopResize = capture_desktop_resize;
	return TRUE;
}

static void capture_post_disconnect(freerdp *instance)
{
	PubSub_UnsubscribeChannelConnected(instance->context->pubSub, on_channel_connected);
	PubSub_UnsubscribeChannelDisconnected(instance->context->pubSub, on_channel_disconnected);
	gdi_free(instance);
}

static BOOL capture_client_new(freerdp *instance, rdpContext *context)
{
	(void)context;
	instance->PreConnect = capture_pre_connect;
	instance->PostConnect = capture_post_connect;
	instance->PostDisconnect = capture_post_disconnect;
	instance->GetAccessToken = client_failsafe_get_access_token;
	/* FreeRDP's terminal prompts for the password and the certificate. */
	instance->AuthenticateEx = client_cli_authenticate_ex;
	instance->VerifyCertificateEx = client_cli_verify_certificate_ex;
	instance->VerifyChangedCertificateEx = client_cli_verify_changed_certificate_ex;
	return TRUE;
}

static int run(freerdp *instance, uint64_t seconds)
{
	HANDLE handles[MAXIMUM_WAIT_OBJECTS];
	uint64_t end_us;
	int result = 0;

	if (!freerdp_connect(instance)) {
		fprintf(stderr, "connection failed: 0x%08" PRIx32 "\n", freerdp_get_last_error(instance->context));
		return 1;
	}
	end_us = seconds > 0 ? now_us() + seconds * 1000000u : 0;
	while (!freerdp_shall_disconnect_context(instance->context)) {
		DWORD count = freerdp_get_event_handles(instance->context, handles, ARRAYSIZE(handles));

		if (count == 0 || WaitForMultipleObjects(count, handles, FALSE, 250) == WAIT_FAILED) {
			result = 1;
			break;
		}
		if (!freerdp_check_event_handles(instance->context)) {
			if (freerdp_get_last_error(instance->context) != FREERDP_ERROR_SUCCESS) {
				result = 1;
			}
			break;
		}
		if (end_us != 0 && now_us() >= end_us) {
			break;
		}
	}
	freerdp_disconnect(instance);
	return result;
}

int main(int argc, char *argv[])
{
	RDP_CLIENT_ENTRY_POINTS entry;
	const char *seconds_text = getenv("AVC420_CAPTURE_SECONDS");
	uint64_t seconds = seconds_text != NULL ? strtoull(seconds_text, NULL, 10) : 0;
	rdpContext *context;
	int result;

	s_dir = getenv("AVC420_CAPTURE_DIR");
	if (s_dir == NULL || s_dir[0] == '\0') {
		s_dir = "avc420-capture";
	}
	if (mkdir(s_dir, 0755) != 0) {
		fprintf(stderr, "cannot create %s: %s (it must not exist yet)\n", s_dir, strerror(errno));
		return 1;
	}

	memset(&entry, 0, sizeof(entry));
	entry.Version = RDP_CLIENT_INTERFACE_VERSION;
	entry.Size = sizeof(RDP_CLIENT_ENTRY_POINTS_V1);
	entry.ContextSize = sizeof(capture_context);
	entry.ClientNew = capture_client_new;

	context = freerdp_client_context_new(&entry);
	if (context == NULL) {
		return 1;
	}
	if (freerdp_client_settings_parse_command_line(context->settings, argc, argv, FALSE) != 0) {
		freerdp_client_settings_command_line_status_print(context->settings, -1, argc, argv);
		freerdp_client_context_free(context);
		return 1;
	}
	if (!freerdp_settings_get_bool(context->settings, FreeRDP_SupportGraphicsPipeline)) {
		fprintf(stderr, "the graphics pipeline is off: add /gfx:AVC420\n");
		freerdp_client_context_free(context);
		return 1;
	}
	freerdp_client_start(context);
	result = run(context->instance, seconds);
	freerdp_client_stop(context);
	freerdp_client_context_free(context);

	printf("%" PRIu64 " surface command(s), %" PRIu64 " AVC420, written to %s", s_counts[0], s_counts[1], s_dir);
	if (s_counts[2] != 0) {
		printf("; %" PRIu64 " could not be written", s_counts[2]);
	}
	printf("\n");
	return result;
}
