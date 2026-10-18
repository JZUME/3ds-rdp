#ifndef WINPR_TESTS_H
#define WINPR_TESTS_H

#include <stdbool.h>
#include <stdint.h>

#define WINPR_TEST_HOST_MAX 64

/* Echo endpoint for the socket tests (scripts/tcp-endpoint.py --echo). */
typedef struct {
	char host[WINPR_TEST_HOST_MAX];
	uint16_t port;
} winpr_test_endpoint;

typedef struct {
	unsigned passed;
	unsigned failed;
	unsigned skipped;
} winpr_test_totals;

/* One-time set-up (WLog file appender, WSAStartup). */
void winpr_tests_init(void);
void winpr_tests_exit(void);

/*
 * Run every test once and log one diag stage per test. The socket tests are
 * skipped when endpoint->host is empty.
 */
void winpr_tests_run(const winpr_test_endpoint *endpoint, winpr_test_totals *totals);

#endif
