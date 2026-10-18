#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * <3ds.h> (via diag.h and net.h) must come before the WinPR headers: libctru
 * has an ERROR_SUCCESS enumerator that WinPR's ERROR_SUCCESS macro would
 * otherwise rewrite into a syntax error.
 */
#include "diag/diag.h"
#include "platform/net.h"

#include <winpr/crypto.h>
#include <winpr/environment.h>
#include <winpr/file.h>
#include <winpr/handle.h>
#include <winpr/interlocked.h>
#include <winpr/library.h>
#include <winpr/n3ds.h>
#include <winpr/path.h>
#include <winpr/registry.h>
#include <winpr/synch.h>
#include <winpr/sysinfo.h>
#include <winpr/thread.h>
#include <winpr/timezone.h>
#include <winpr/winsock.h>
#include <winpr/wlog.h>

#include <openssl/rand.h>

#include "winpr_tests.h"

/*
 * Each test fills detail with its measurements and returns pass/fail.
 * Timing bounds are deliberately loose: the point is to catch waits that do
 * not wake, wake far too late or return the wrong object, and to log the real
 * figures for docs/winpr-3ds.md.
 */
typedef bool (*test_fn)(char *detail, size_t size);

/* Paths without a device prefix resolve against sdmc, libctru's default device. */
#define TEST_DIR "/3ds/3ds-rdp/winpr-test"
#define WLOG_FILE "winpr-wlog.log"

#define THREADS 4
#define THREAD_ITERATIONS 1000
#define WAKE_REPEATS 10
#define ECHO_REPEATS 20

static wLog *s_log;
static bool s_wsa;

static u64 now_us(void)
{
	return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000000);
}

static bool hex_equals(const BYTE *data, size_t len, const char *hex)
{
	char text[2 * 64 + 1];

	if (len > 64 || strlen(hex) != 2 * len) {
		return false;
	}
	for (size_t i = 0; i < len; i++) {
		snprintf(&text[2 * i], 3, "%02x", data[i]);
	}
	return strcmp(text, hex) == 0;
}

/* --- time --------------------------------------------------------------- */

static bool test_time(char *detail, size_t size)
{
	TIME_ZONE_INFORMATION tz;
	UINT64 tick0 = GetTickCount64();
	UINT64 ns0 = winpr_GetTickCount64NS();
	u64 us0 = now_us();

	Sleep(20);

	UINT64 tick1 = GetTickCount64();
	UINT64 ns1 = winpr_GetTickCount64NS();
	u64 slept = now_us() - us0;
	UINT64 unix_s = winpr_GetUnixTimeNS() / 1000000000ULL;
	DWORD zone = GetTimeZoneInformation(&tz);

	snprintf(detail, size, "Sleep(20) %llu us, tick +%llu ms, ns +%llu us, unix %llu, tz bias %ld id %lu",
		(unsigned long long)slept, (unsigned long long)(tick1 - tick0),
		(unsigned long long)((ns1 - ns0) / 1000), (unsigned long long)unix_s, (long)tz.Bias,
		(unsigned long)zone);

	return slept >= 20000 && slept < 40000 && tick1 - tick0 >= 19 && tick1 - tick0 <= 40 &&
		ns1 > ns0 && zone != (DWORD)-1;
}

/* --- events -------------------------------------------------------------- */

static bool test_event(char *detail, size_t size)
{
	HANDLE event = CreateEventA(NULL, TRUE, FALSE, NULL);
	bool ok = event != NULL;
	u64 start;
	u64 waited = 0;

	if (ok) {
		ok = WaitForSingleObject(event, 0) == WAIT_TIMEOUT;
		ok = SetEvent(event) && ok;
		ok = WaitForSingleObject(event, 0) == WAIT_OBJECT_0 && ok;
		/* Manual reset: still signalled. */
		ok = WaitForSingleObject(event, 0) == WAIT_OBJECT_0 && ok;
		ok = ResetEvent(event) && ok;

		start = now_us();
		ok = WaitForSingleObject(event, 30) == WAIT_TIMEOUT && ok;
		waited = now_us() - start;
		ok = waited >= 29000 && waited < 60000 && ok;
		ok = CloseHandle(event) && ok;
	}

	snprintf(detail, size, "set/reset ok, 30 ms timeout took %llu us", (unsigned long long)waited);
	return ok;
}

static bool test_wait_multiple(char *detail, size_t size)
{
	HANDLE events[3] = { NULL, NULL, NULL };
	bool ok = true;
	DWORD any = WAIT_FAILED;
	DWORD partial = WAIT_FAILED;
	DWORD all = WAIT_FAILED;

	for (int i = 0; i < 3; i++) {
		events[i] = CreateEventA(NULL, TRUE, FALSE, NULL);
		ok = events[i] != NULL && ok;
	}

	if (ok) {
		SetEvent(events[2]);
		any = WaitForMultipleObjects(3, events, FALSE, 0);
		partial = WaitForMultipleObjects(3, events, TRUE, 20);
		SetEvent(events[0]);
		SetEvent(events[1]);
		all = WaitForMultipleObjects(3, events, TRUE, 0);
		ok = any == WAIT_OBJECT_0 + 2 && partial == WAIT_TIMEOUT && all == WAIT_OBJECT_0;
	}

	for (int i = 0; i < 3; i++) {
		if (events[i] != NULL) {
			CloseHandle(events[i]);
		}
	}

	snprintf(detail, size, "any=0x%lx all(2 of 3)=0x%lx all=0x%lx", (unsigned long)any,
		(unsigned long)partial, (unsigned long)all);
	return ok;
}

typedef struct {
	HANDLE event;
	DWORD delay_ms;
	u64 set_us;
} setter_arg;

static DWORD WINAPI set_later(LPVOID param)
{
	setter_arg *arg = param;

	Sleep(arg->delay_ms);
	arg->set_us = now_us();
	SetEvent(arg->event);
	return 0;
}

static bool test_event_wake(char *detail, size_t size)
{
	u64 max = 0;
	u64 sum = 0;
	int woke = 0;

	for (int i = 0; i < WAKE_REPEATS; i++) {
		setter_arg arg = { CreateEventA(NULL, TRUE, FALSE, NULL), 20, 0 };
		HANDLE thread;

		if (arg.event == NULL) {
			break;
		}
		thread = CreateThread(NULL, 0, set_later, &arg, 0, NULL);
		if (thread == NULL) {
			CloseHandle(arg.event);
			break;
		}

		if (WaitForSingleObject(arg.event, 1000) == WAIT_OBJECT_0) {
			u64 late = now_us() - arg.set_us;
			woke++;
			sum += late;
			if (late > max) {
				max = late;
			}
		}

		WaitForSingleObject(thread, INFINITE);
		CloseHandle(thread);
		CloseHandle(arg.event);
	}

	snprintf(detail, size, "%d/%d woke, SetEvent->wake avg %llu max %llu us", woke, WAKE_REPEATS,
		(unsigned long long)(woke ? sum / woke : 0), (unsigned long long)max);
	return woke == WAKE_REPEATS && max < 20000;
}

/* --- threads and locks ---------------------------------------------------- */

typedef struct {
	DWORD index;
	LONG volatile *atomic;
	CRITICAL_SECTION *lock;
	long *locked;
	bool tls_ok;
} worker_arg;

static DWORD WINAPI worker(LPVOID param)
{
	worker_arg *arg = param;

	SetLastError(1000 + arg->index);
	for (int i = 0; i < THREAD_ITERATIONS; i++) {
		InterlockedIncrement(arg->atomic);
		EnterCriticalSection(arg->lock);
		(*arg->locked)++;
		LeaveCriticalSection(arg->lock);
		/* Same-priority threads on one core only switch when one blocks. */
		if (i % 250 == 0) {
			Sleep(1);
		}
	}
	arg->tls_ok = GetLastError() == 1000 + arg->index;
	return 100 + arg->index;
}

static bool test_threads(char *detail, size_t size)
{
	HANDLE threads[THREADS];
	worker_arg args[THREADS];
	CRITICAL_SECTION lock;
	LONG volatile atomic = 0;
	long locked = 0;
	int created = 0;
	bool ok = true;
	DWORD joined = WAIT_FAILED;
	u64 start = now_us();

	InitializeCriticalSection(&lock);
	SetLastError(7);

	for (int i = 0; i < THREADS; i++) {
		args[i] = (worker_arg){ (DWORD)i, &atomic, &lock, &locked, false };
		threads[i] = CreateThread(NULL, 0, worker, &args[i], 0, NULL);
		if (threads[i] == NULL) {
			ok = false;
			break;
		}
		created++;
	}

	if (created > 0) {
		joined = WaitForMultipleObjects((DWORD)created, threads, TRUE, 10000);
		ok = joined == WAIT_OBJECT_0 && ok;
	}

	for (int i = 0; i < created; i++) {
		DWORD code = 0;
		ok = GetExitCodeThread(threads[i], &code) && code == 100 + (DWORD)i && args[i].tls_ok && ok;
		CloseHandle(threads[i]);
	}
	DeleteCriticalSection(&lock);

	ok = GetLastError() == 7 && ok;
	ok = atomic == THREADS * THREAD_ITERATIONS && locked == THREADS * THREAD_ITERATIONS && ok;

	snprintf(detail, size, "%d threads, join 0x%lx, interlocked %ld, critsec %ld, %llu us", created,
		(unsigned long)joined, (long)atomic, locked, (unsigned long long)(now_us() - start));
	return ok;
}

typedef struct {
	HANDLE mutex;
	long *counter;
	DWORD wait_ms;
	DWORD result;
	u64 waited_us;
} mutex_arg;

static DWORD WINAPI mutex_worker(LPVOID param)
{
	mutex_arg *arg = param;

	for (int i = 0; i < 200; i++) {
		if (WaitForSingleObject(arg->mutex, INFINITE) != WAIT_OBJECT_0) {
			return 1;
		}
		(*arg->counter)++;
		ReleaseMutex(arg->mutex);
	}
	return 0;
}

static DWORD WINAPI mutex_try(LPVOID param)
{
	mutex_arg *arg = param;
	u64 start = now_us();

	arg->result = WaitForSingleObject(arg->mutex, arg->wait_ms);
	arg->waited_us = now_us() - start;
	if (arg->result == WAIT_OBJECT_0) {
		ReleaseMutex(arg->mutex);
	}
	return 0;
}

static bool test_mutex(char *detail, size_t size)
{
	HANDLE mutex = CreateMutexA(NULL, FALSE, NULL);
	long counter = 0;
	mutex_arg arg = { mutex, &counter, 20, WAIT_FAILED, 0 };
	HANDLE threads[2] = { NULL, NULL };
	bool ok = mutex != NULL;

	if (ok) {
		threads[0] = CreateThread(NULL, 0, mutex_worker, &arg, 0, NULL);
		threads[1] = CreateThread(NULL, 0, mutex_worker, &arg, 0, NULL);
		ok = threads[0] != NULL && threads[1] != NULL;
		if (ok) {
			ok = WaitForMultipleObjects(2, threads, TRUE, 10000) == WAIT_OBJECT_0;
		}
		for (int i = 0; i < 2; i++) {
			if (threads[i] != NULL) {
				CloseHandle(threads[i]);
			}
		}
		ok = counter == 400 && ok;

		/* Held here, so a 20 ms timed wait from another thread must time out. */
		ok = WaitForSingleObject(mutex, INFINITE) == WAIT_OBJECT_0 && ok;
		threads[0] = CreateThread(NULL, 0, mutex_try, &arg, 0, NULL);
		if (threads[0] != NULL) {
			WaitForSingleObject(threads[0], INFINITE);
			CloseHandle(threads[0]);
		}
		ReleaseMutex(mutex);
		ok = arg.result == WAIT_TIMEOUT && ok;
		CloseHandle(mutex);
	}

	snprintf(detail, size, "counter %ld, contended 20 ms wait 0x%lx after %llu us", counter,
		(unsigned long)arg.result, (unsigned long long)arg.waited_us);
	return ok;
}

typedef struct {
	HANDLE semaphore;
	u64 released_us;
} release_arg;

static DWORD WINAPI release_later(LPVOID param)
{
	release_arg *arg = param;

	Sleep(10);
	arg->released_us = now_us();
	ReleaseSemaphore(arg->semaphore, 1, NULL);
	return 0;
}

static bool test_semaphore(char *detail, size_t size)
{
	HANDLE semaphore = CreateSemaphoreA(NULL, 0, 4, NULL);
	release_arg arg = { semaphore, 0 };
	u64 late = 0;
	bool ok = semaphore != NULL;

	if (ok) {
		HANDLE thread;

		ok = WaitForSingleObject(semaphore, 0) == WAIT_TIMEOUT;
		ok = ReleaseSemaphore(semaphore, 2, NULL) && ok;
		ok = WaitForSingleObject(semaphore, 0) == WAIT_OBJECT_0 && ok;
		ok = WaitForSingleObject(semaphore, 0) == WAIT_OBJECT_0 && ok;
		ok = WaitForSingleObject(semaphore, 0) == WAIT_TIMEOUT && ok;

		thread = CreateThread(NULL, 0, release_later, &arg, 0, NULL);
		ok = thread != NULL && ok;
		if (thread != NULL) {
			ok = WaitForSingleObject(semaphore, 1000) == WAIT_OBJECT_0 && ok;
			late = now_us() - arg.released_us;
			WaitForSingleObject(thread, INFINITE);
			CloseHandle(thread);
		}
		ok = CloseHandle(semaphore) && ok;
	}

	snprintf(detail, size, "counts ok, cross-thread release->wake %llu us", (unsigned long long)late);
	return ok;
}

typedef struct {
	DWORD index;
	bool ok;
} tls_arg;

static DWORD WINAPI tls_worker(LPVOID param)
{
	tls_arg *arg = param;
	DWORD index = arg->index;

	/* A new thread starts with NULL, and its value is its own. */
	arg->ok = TlsGetValue(index) == NULL && TlsSetValue(index, (LPVOID)0x5678) &&
		TlsGetValue(index) == (LPVOID)0x5678;
	return 0;
}

static bool test_tls(char *detail, size_t size)
{
	DWORD index = TlsAlloc();
	tls_arg arg = { index, false };
	bool main_kept = false;
	bool recycled_null = false;
	HANDLE thread;

	if (index == TLS_OUT_OF_INDEXES) {
		snprintf(detail, size, "TlsAlloc failed");
		return false;
	}

	TlsSetValue(index, (LPVOID)0x1234);
	thread = CreateThread(NULL, 0, tls_worker, &arg, 0, NULL);
	if (thread != NULL) {
		WaitForSingleObject(thread, INFINITE);
		CloseHandle(thread);
	}
	main_kept = TlsGetValue(index) == (LPVOID)0x1234;
	TlsFree(index);

	/* A recycled slot must not show the old value. */
	index = TlsAlloc();
	if (index != TLS_OUT_OF_INDEXES) {
		recycled_null = TlsGetValue(index) == NULL;
		TlsFree(index);
	}

	snprintf(detail, size, "thread own value %s, main kept %s, recycled key NULL %s", arg.ok ? "ok" : "BAD",
		main_kept ? "ok" : "BAD", recycled_null ? "ok" : "BAD");
	return thread != NULL && arg.ok && main_kept && recycled_null;
}

static LONG volatile s_once_calls;

static BOOL CALLBACK once_fn(PINIT_ONCE once, PVOID param, PVOID *context)
{
	(void)once;
	(void)param;
	(void)context;
	InterlockedIncrement(&s_once_calls);
	return TRUE;
}

static bool test_init_once(char *detail, size_t size)
{
	INIT_ONCE once = INIT_ONCE_STATIC_INIT;
	LONG before = s_once_calls;
	bool ok = InitOnceExecuteOnce(&once, once_fn, NULL, NULL);

	ok = InitOnceExecuteOnce(&once, once_fn, NULL, NULL) && ok;
	snprintf(detail, size, "callback ran %ld time(s)", (long)(s_once_calls - before));
	return ok && s_once_calls - before == 1;
}

/* --- entropy and crypto ----------------------------------------------------- */

/* Which system service can supply entropy (n3ds_entropy.c tries PS, then SSLC). */
static const char *entropy_services(void)
{
	BYTE probe[16];
	bool ps = false;
	bool sslc = false;

	if (R_SUCCEEDED(psInit())) {
		ps = R_SUCCEEDED(PS_GenerateRandomBytes(probe, sizeof(probe)));
		psExit();
	}
	if (R_SUCCEEDED(sslcInit(0))) {
		sslc = R_SUCCEEDED(sslcGenerateRandomData(probe, sizeof(probe)));
		sslcExit();
	}
	return ps ? (sslc ? "ps+sslc" : "ps") : (sslc ? "sslc only" : "NONE");
}

static bool test_entropy(char *detail, size_t size)
{
	BYTE direct[32] = { 0 };
	BYTE a[32] = { 0 };
	BYTE b[32] = { 0 };
	BYTE zero[32] = { 0 };
	int got = getentropy(direct, sizeof(direct));
	int ra = winpr_RAND(a, sizeof(a));
	int rb = winpr_RAND(b, sizeof(b));
	int status = RAND_status();

	snprintf(detail, size, "%s, getentropy %d, winpr_RAND %d/%d, RAND_status %d, %02x%02x%02x%02x..",
		entropy_services(), got, ra, rb, status, a[0], a[1], a[2], a[3]);

	return got == 0 && ra == 0 && rb == 0 && status == 1 && memcmp(direct, zero, sizeof(zero)) != 0 &&
		memcmp(a, zero, sizeof(zero)) != 0 && memcmp(a, b, sizeof(a)) != 0;
}

static bool test_crypto(char *detail, size_t size)
{
	static const char abc[] = "abc";
	static const char jefe_msg[] = "what do ya want for nothing?";
	BYTE sha256[32];
	BYTE md5[16];
	BYTE md4[16];
	BYTE hmac[16];
	BYTE rc4[9];
	WINPR_RC4_CTX *ctx;
	bool sha_ok;
	bool md5_ok;
	bool md4_ok;
	bool hmac_ok;
	bool rc4_ok = false;

	sha_ok = winpr_Digest(WINPR_MD_SHA256, abc, 3, sha256, sizeof(sha256)) &&
		hex_equals(sha256, sizeof(sha256), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	md5_ok = winpr_Digest(WINPR_MD_MD5, abc, 3, md5, sizeof(md5)) &&
		hex_equals(md5, sizeof(md5), "900150983cd24fb0d6963f7d28e17f72");
	/* MD4 and RC4 are WinPR's internal copies (NTLM); the rest is OpenSSL. */
	md4_ok = winpr_Digest(WINPR_MD_MD4, abc, 3, md4, sizeof(md4)) &&
		hex_equals(md4, sizeof(md4), "a448017aaf21d8525fc10ae87aa6729d");
	hmac_ok = winpr_HMAC(WINPR_MD_MD5, "Jefe", 4, jefe_msg, strlen(jefe_msg), hmac, sizeof(hmac)) &&
		hex_equals(hmac, sizeof(hmac), "750c783e6ab0b503eaa86e310a5db738");

	ctx = winpr_RC4_New("Key", 3);
	if (ctx != NULL) {
		rc4_ok = winpr_RC4_Update(ctx, 9, "Plaintext", rc4) &&
			hex_equals(rc4, sizeof(rc4), "bbf316e8d940af0ad3");
		winpr_RC4_Free(ctx);
	}

	snprintf(detail, size, "sha256 %s md5 %s md4 %s hmac-md5 %s rc4 %s", sha_ok ? "ok" : "BAD",
		md5_ok ? "ok" : "BAD", md4_ok ? "ok" : "BAD", hmac_ok ? "ok" : "BAD", rc4_ok ? "ok" : "BAD");
	return sha_ok && md5_ok && md4_ok && hmac_ok && rc4_ok;
}

/* --- files, paths, environment --------------------------------------------- */

static bool test_files(char *detail, size_t size)
{
	static const char path[] = TEST_DIR "/a/b/data.bin";
	BYTE out[4096];
	BYTE in[sizeof(out)];
	DWORD written = 0;
	DWORD read = 0;
	HANDLE file;
	bool made_dev = winpr_PathMakePath("sdmc:" TEST_DIR "/a/b", NULL);
	bool made = winpr_PathMakePath(TEST_DIR "/a/b", NULL);
	bool ok = made;

	for (size_t i = 0; i < sizeof(out); i++) {
		out[i] = (BYTE)(i * 7 + 3);
	}

	file = winpr_CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	ok = file != INVALID_HANDLE_VALUE && ok;
	if (file != INVALID_HANDLE_VALUE) {
		ok = WriteFile(file, out, sizeof(out), &written, NULL) && written == sizeof(out) && ok;
		CloseHandle(file);
	}

	file = winpr_CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	ok = file != INVALID_HANDLE_VALUE && ok;
	if (file != INVALID_HANDLE_VALUE) {
		ok = ReadFile(file, in, sizeof(in), &read, NULL) && read == sizeof(in) && ok;
		CloseHandle(file);
	}
	ok = memcmp(in, out, sizeof(out)) == 0 && ok;

	ok = winpr_PathFileExists(path) && ok;
	ok = winpr_DeleteFile(path) && ok;
	ok = !winpr_PathFileExists(path) && ok;
	ok = winpr_RemoveDirectory(TEST_DIR "/a/b") && winpr_RemoveDirectory(TEST_DIR "/a") && ok;

	snprintf(detail, size, "mkpath sdmc: %s, /: %s; 4 KiB write %lu read %lu", made_dev ? "ok" : "no",
		made ? "ok" : "FAIL", (unsigned long)written, (unsigned long)read);
	return ok;
}

static bool test_environment(char *detail, size_t size)
{
	char name[64] = "";
	DWORD len = sizeof(name);
	BOOL have_name = GetComputerNameExA(ComputerNameNetBIOS, name, &len);
	char *home = GetKnownPath(KNOWN_PATH_HOME);
	char *temp = GetKnownPath(KNOWN_PATH_TEMP);
	HKEY key = NULL;
	LONG reg = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\FreeRDP\\FreeRDP", 0, KEY_READ, &key);
	HMODULE lib = LoadLibraryA("libnothing.so");

	snprintf(detail, size, "name %s '%s', home %s, temp %s, reg %ld, LoadLibrary %s",
		have_name ? "ok" : "none", name, home ? home : "(null)", temp ? temp : "(null)", (long)reg,
		lib ? "loaded?!" : "NULL");

	if (key != NULL && reg == ERROR_SUCCESS) {
		RegCloseKey(key);
	}
	free(home);
	free(temp);
	/* Only the hard requirements fail the test; the rest is logged for T05. */
	return lib == NULL;
}

static bool test_wlog(char *detail, size_t size)
{
	static const char path[] = DIAG_DIR "/" WLOG_FILE;
	struct stat before;
	struct stat after;
	bool had = stat(path, &before) == 0;
	BOOL printed = FALSE;

	if (s_log != NULL) {
		WLog_Print(s_log, WLOG_INFO, "winpr-test marker %llu", (unsigned long long)now_us());
		printed = TRUE;
	}

	bool grew = stat(path, &after) == 0 && (!had || after.st_size > before.st_size);
	snprintf(detail, size, "logger %s, %s %s", printed ? "ok" : "none", WLOG_FILE,
		grew ? "grew" : "did not grow");
	return printed && grew;
}

/* --- sockets ---------------------------------------------------------------- */

typedef struct {
	SOCKET socket;
	WSAEVENT readable;
	HANDLE abort;
} socket_ctx;

static bool open_socket(const winpr_test_endpoint *endpoint, socket_ctx *ctx, char *detail, size_t size)
{
	net_result result;
	int fd = net_tcp_connect(endpoint->host, endpoint->port, 5000, NULL, &result);

	ctx->socket = INVALID_SOCKET;
	ctx->readable = NULL;
	ctx->abort = NULL;

	if (fd < 0) {
		snprintf(detail, size, "connect %s:%u failed: %s", endpoint->host, endpoint->port,
			net_error_text(&result));
		return false;
	}

	ctx->socket = (SOCKET)fd;
	ctx->readable = WSACreateEvent();
	ctx->abort = CreateEventA(NULL, TRUE, FALSE, NULL);
	if (ctx->readable == NULL || ctx->abort == NULL ||
		WSAEventSelect(ctx->socket, ctx->readable, FD_READ | FD_CLOSE) != 0) {
		snprintf(detail, size, "event set-up failed (wsa %d)", WSAGetLastError());
		return false;
	}
	return true;
}

static void close_socket(socket_ctx *ctx)
{
	if (ctx->readable != NULL) {
		WSACloseEvent(ctx->readable);
	}
	if (ctx->abort != NULL) {
		CloseHandle(ctx->abort);
	}
	if (ctx->socket != INVALID_SOCKET) {
		shutdown((int)ctx->socket, SHUT_RDWR);
		closesocket((int)ctx->socket);
	}
}

/* One byte to the echo endpoint and back. Returns the round trip in us, or 0. */
static u64 echo_once(socket_ctx *ctx, bool winpr_wait)
{
	char byte = 'x';
	u64 start = now_us();

	if (_send(ctx->socket, &byte, 1, 0) != 1) {
		return 0;
	}

	if (winpr_wait) {
		HANDLE handles[2] = { ctx->readable, ctx->abort };
		if (WaitForMultipleObjects(2, handles, FALSE, 1000) != WAIT_OBJECT_0) {
			return 0;
		}
	} else {
		struct pollfd pfd = { (int)ctx->socket, POLLIN, 0 };
		if (poll(&pfd, 1, 1000) != 1) {
			return 0;
		}
	}

	if (_recv(ctx->socket, &byte, 1, 0) != 1) {
		return 0;
	}
	return now_us() - start;
}

static bool test_socket_wait(const winpr_test_endpoint *endpoint, char *detail, size_t size)
{
	socket_ctx ctx;
	setter_arg arg = { NULL, 20, 0 };
	HANDLE handles[2];
	HANDLE thread;
	u64 start;
	u64 idle;
	u64 late = 0;
	DWORD idle_result;
	DWORD abort_result = WAIT_FAILED;

	if (!open_socket(endpoint, &ctx, detail, size)) {
		close_socket(&ctx);
		return false;
	}

	handles[0] = ctx.readable;
	handles[1] = ctx.abort;

	/* Nothing sent: a 50 ms wait on socket + event must time out on time. */
	start = now_us();
	idle_result = WaitForMultipleObjects(2, handles, FALSE, 50);
	idle = now_us() - start;

	/* An event set from another thread must end a wait that includes a socket. */
	arg.event = ctx.abort;
	thread = CreateThread(NULL, 0, set_later, &arg, 0, NULL);
	if (thread != NULL) {
		abort_result = WaitForMultipleObjects(2, handles, FALSE, 1000);
		late = now_us() - arg.set_us;
		WaitForSingleObject(thread, INFINITE);
		CloseHandle(thread);
	}

	snprintf(detail, size, "slice %lu ms: idle 50 ms took %llu us (0x%lx), SetEvent->wake %llu us (0x%lx)",
		(unsigned long)winpr_n3ds_get_poll_slice(), (unsigned long long)idle, (unsigned long)idle_result,
		(unsigned long long)late, (unsigned long)abort_result);

	close_socket(&ctx);
	return idle_result == WAIT_TIMEOUT && idle >= 49000 && idle < 50000 + 1000 * winpr_n3ds_get_poll_slice() + 20000 &&
		abort_result == WAIT_OBJECT_0 + 1 && late < 1000 * winpr_n3ds_get_poll_slice() + 20000;
}

static void rtt_stats(const u64 *rtt, int n, u64 *min, u64 *avg, u64 *max)
{
	u64 sum = 0;

	*min = UINT64_MAX;
	*max = 0;
	for (int i = 0; i < n; i++) {
		sum += rtt[i];
		if (rtt[i] < *min) {
			*min = rtt[i];
		}
		if (rtt[i] > *max) {
			*max = rtt[i];
		}
	}
	*avg = n ? sum / n : 0;
	if (n == 0) {
		*min = 0;
	}
}

static bool test_socket_echo(const winpr_test_endpoint *endpoint, char *detail, size_t size)
{
	socket_ctx ctx;
	u64 raw[ECHO_REPEATS];
	u64 wrapped[ECHO_REPEATS];
	int nraw = 0;
	int nwrapped = 0;
	u64 rmin, ravg, rmax, wmin, wavg, wmax;

	if (!open_socket(endpoint, &ctx, detail, size)) {
		close_socket(&ctx);
		return false;
	}

	/*
	 * Round trips through the echo endpoint, alternating a direct SOC poll()
	 * with WinPR's WaitForMultipleObjects. The difference is what the wait
	 * layer costs; a raw figure near the slice means poll() itself does not
	 * wake early on readable data.
	 */
	for (int i = 0; i < ECHO_REPEATS; i++) {
		u64 r = echo_once(&ctx, false);
		u64 w = echo_once(&ctx, true);
		if (r) {
			raw[nraw++] = r;
		}
		if (w) {
			wrapped[nwrapped++] = w;
		}
	}

	rtt_stats(raw, nraw, &rmin, &ravg, &rmax);
	rtt_stats(wrapped, nwrapped, &wmin, &wavg, &wmax);
	snprintf(detail, size, "rtt us poll %llu/%llu/%llu (%d) winpr %llu/%llu/%llu (%d)",
		(unsigned long long)rmin, (unsigned long long)ravg, (unsigned long long)rmax, nraw,
		(unsigned long long)wmin, (unsigned long long)wavg, (unsigned long long)wmax, nwrapped);

	close_socket(&ctx);
	return nraw == ECHO_REPEATS && nwrapped == ECHO_REPEATS;
}

/* --- runner ----------------------------------------------------------------- */

typedef struct {
	const char *name;
	test_fn fn;
} test_case;

static const test_case s_tests[] = {
	{ "time", test_time },
	{ "event", test_event },
	{ "waitmul", test_wait_multiple },
	{ "wake", test_event_wake },
	{ "threads", test_threads },
	{ "tls", test_tls },
	{ "mutex", test_mutex },
	{ "sem", test_semaphore },
	{ "once", test_init_once },
	{ "entropy", test_entropy },
	{ "crypto", test_crypto },
	{ "files", test_files },
	{ "env", test_environment },
	{ "wlog", test_wlog },
};

void winpr_tests_init(void)
{
	WSADATA wsa;
	wLog *root = WLog_GetRoot();

	/* WinPR's own messages go to a file; the bottom screen is the test log. */
	if (root != NULL && WLog_SetLogAppenderType(root, WLOG_APPENDER_FILE)) {
		wLogAppender *appender = WLog_GetLogAppender(root);
		WLog_ConfigureAppender(appender, "outputfilepath", (void *)DIAG_DIR);
		WLog_ConfigureAppender(appender, "outputfilename", (void *)WLOG_FILE);
		WLog_SetLogLevel(root, WLOG_INFO);
	}
	s_log = WLog_Get("com.3ds-rdp.winpr-test");

	s_wsa = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
	diag_logf("WSAStartup %s", s_wsa ? "ok" : "failed");
}

void winpr_tests_exit(void)
{
	if (s_wsa) {
		WSACleanup();
	}
}

static void record(const char *name, bool ok, u64 start, const char *detail, winpr_test_totals *totals)
{
	diag_stage(name, ok, (u32)((now_us() - start) / 1000), "%s", detail);
	if (ok) {
		totals->passed++;
	} else {
		totals->failed++;
	}
}

void winpr_tests_run(const winpr_test_endpoint *endpoint, winpr_test_totals *totals)
{
	char detail[160];

	for (size_t i = 0; i < sizeof(s_tests) / sizeof(s_tests[0]); i++) {
		u64 start = now_us();
		bool ok;

		detail[0] = '\0';
		ok = s_tests[i].fn(detail, sizeof(detail));
		record(s_tests[i].name, ok, start, detail, totals);
	}

	if (endpoint->host[0] == '\0' || !net_ready()) {
		diag_logf("sock    skip  no echo host set (X) or no network");
		totals->skipped += 2;
		return;
	}

	{
		u64 start = now_us();
		bool ok = test_socket_wait(endpoint, detail, sizeof(detail));
		record("sockwait", ok, start, detail, totals);

		start = now_us();
		ok = test_socket_echo(endpoint, detail, sizeof(detail));
		record("echo", ok, start, detail, totals);
	}
}
