#include <check.h>
#include <endian.h>
#include <stdint.h>
#include <string.h>

#include "../include/csp/csp.h"
#include "../include/csp/csp_buffer.h"
#include "../include/csp/csp_sfp.h"
#include "../src/csp_conn.h"

Suite * sfp_suite(void);

typedef struct {
	uint8_t buf[512];
	uint32_t written;
	int call_count;
	int fail_after;
	int fail_err;
} write_ctx_t;

static int write_cb(const uint8_t * data, uint32_t length, uint32_t offset, uint32_t totalsize, void * ctx_v) {

	(void)totalsize;
	write_ctx_t * ctx = ctx_v;
	ctx->call_count++;

	if ((ctx->fail_after > 0) && (ctx->call_count >= ctx->fail_after)) {
		return ctx->fail_err;
	}

	if ((offset + length) <= sizeof(ctx->buf)) {
		memcpy(ctx->buf + offset, data, length);
	}
	ctx->written += length;
	return CSP_ERR_NONE;
}

static csp_conn_t * open_test_conn(int * free_buffers) {

	csp_conf.version = 2;
	csp_init();

	*free_buffers = csp_buffer_remaining();
	csp_conn_t * conn = csp_connect(CSP_PRIO_NORM, 1, 10, 100, CSP_O_NONE);
	ck_assert_ptr_nonnull(conn);
	return conn;
}

static void close_test_conn(csp_conn_t * conn, int expected_buffers) {

	csp_close(conn);
	ck_assert_int_eq(csp_buffer_remaining(), expected_buffers);
}

static csp_packet_t * make_sfp_packet(uint32_t offset, uint32_t totalsize, const uint8_t * payload, uint32_t plen) {

	csp_packet_t * pkt = csp_buffer_get(0);
	ck_assert_ptr_nonnull(pkt);

	memcpy(pkt->data, payload, plen);
	pkt->length = (uint16_t)plen;

	/* Append SFP header matching csp_sfp_header_add() wire layout (offset, totalsize in BE). */
	uint32_t off_be = htobe32(offset);
	uint32_t tot_be = htobe32(totalsize);
	memcpy(pkt->data + pkt->length, &off_be, sizeof(off_be));
	pkt->length += sizeof(off_be);
	memcpy(pkt->data + pkt->length, &tot_be, sizeof(tot_be));
	pkt->length += sizeof(tot_be);

	pkt->id.flags |= CSP_FFRAG;

	return pkt;
}

/*
 * Mid-stream timeout via first_packet != NULL:
 * Fragment 1 writes 60 of 100 bytes (user->write returns CSP_ERR_NONE),
 * then csp_read() times out returning NULL. Before the fix, `error` still
 * held CSP_ERR_NONE and csp_sfp_recv_fp() falsely reported success (#1052).
 */
START_TEST(test_sfp_recv_mid_stream_timeout_returns_timedout)
{
	int free_buffers = 0;
	csp_conn_t * conn = open_test_conn(&free_buffers);

	uint8_t payload[60];
	memset(payload, 0xAB, sizeof(payload));

	csp_packet_t * first = make_sfp_packet(0, 100, payload, sizeof(payload));

	write_ctx_t wctx = {0};
	const csp_sfp_recv_t user = { .write = write_cb, .data = &wctx };

	int rc = csp_sfp_recv_fp(conn, &user, 20, first);

	ck_assert_int_eq(rc, CSP_ERR_TIMEDOUT);
	ck_assert_int_eq(wctx.call_count, 1);
	ck_assert_uint_eq(wctx.written, sizeof(payload));

	close_test_conn(conn, free_buffers);
}
END_TEST

/*
 * Multi-fragment mid-stream timeout via rx_queue (first_packet == NULL):
 * Two queued fragments arrive (40 + 30 of 100 bytes) so the while-loop
 * executes csp_read() once successfully before timing out on the third read.
 */
START_TEST(test_sfp_recv_multi_fragment_timeout_via_queue)
{
	int free_buffers = 0;
	csp_conn_t * conn = open_test_conn(&free_buffers);

	uint8_t frag1[40];
	uint8_t frag2[30];
	memset(frag1, 0x11, sizeof(frag1));
	memset(frag2, 0x22, sizeof(frag2));

	ck_assert_int_eq(csp_conn_enqueue_packet(conn, make_sfp_packet(0, 100, frag1, sizeof(frag1))), CSP_ERR_NONE);
	ck_assert_int_eq(csp_conn_enqueue_packet(conn, make_sfp_packet(40, 100, frag2, sizeof(frag2))), CSP_ERR_NONE);

	write_ctx_t wctx = {0};
	const csp_sfp_recv_t user = { .write = write_cb, .data = &wctx };

	int rc = csp_sfp_recv(conn, &user, 20);

	ck_assert_int_eq(rc, CSP_ERR_TIMEDOUT);
	ck_assert_int_eq(wctx.call_count, 2);
	ck_assert_uint_eq(wctx.written, sizeof(frag1) + sizeof(frag2));
	ck_assert_mem_eq(wctx.buf, frag1, sizeof(frag1));
	ck_assert_mem_eq(wctx.buf + sizeof(frag1), frag2, sizeof(frag2));

	close_test_conn(conn, free_buffers);
}
END_TEST

/* Complete multi-fragment transfer via rx_queue still succeeds. */
START_TEST(test_sfp_recv_complete_multi_fragment_succeeds)
{
	int free_buffers = 0;
	csp_conn_t * conn = open_test_conn(&free_buffers);

	uint8_t frag1[40];
	uint8_t frag2[60];
	memset(frag1, 0xCA, sizeof(frag1));
	memset(frag2, 0xFE, sizeof(frag2));

	ck_assert_int_eq(csp_conn_enqueue_packet(conn, make_sfp_packet(0, 100, frag1, sizeof(frag1))), CSP_ERR_NONE);
	ck_assert_int_eq(csp_conn_enqueue_packet(conn, make_sfp_packet(40, 100, frag2, sizeof(frag2))), CSP_ERR_NONE);

	write_ctx_t wctx = {0};
	const csp_sfp_recv_t user = { .write = write_cb, .data = &wctx };

	int rc = csp_sfp_recv(conn, &user, 20);

	ck_assert_int_eq(rc, CSP_ERR_NONE);
	ck_assert_int_eq(wctx.call_count, 2);
	ck_assert_uint_eq(wctx.written, 100);
	ck_assert_mem_eq(wctx.buf, frag1, sizeof(frag1));
	ck_assert_mem_eq(wctx.buf + sizeof(frag1), frag2, sizeof(frag2));

	close_test_conn(conn, free_buffers);
}
END_TEST

/* Initial csp_read() timeout with first_packet == NULL returns CSP_ERR_TIMEDOUT. */
START_TEST(test_sfp_recv_first_read_timeout)
{
	int free_buffers = 0;
	csp_conn_t * conn = open_test_conn(&free_buffers);

	write_ctx_t wctx = {0};
	const csp_sfp_recv_t user = { .write = write_cb, .data = &wctx };

	int rc = csp_sfp_recv(conn, &user, 20);

	ck_assert_int_eq(rc, CSP_ERR_TIMEDOUT);
	ck_assert_int_eq(wctx.call_count, 0);

	close_test_conn(conn, free_buffers);
}
END_TEST

/* Callback error via goto error must not be overwritten with CSP_ERR_TIMEDOUT. */
START_TEST(test_sfp_recv_write_error_preserved)
{
	int free_buffers = 0;
	csp_conn_t * conn = open_test_conn(&free_buffers);

	uint8_t payload[60];
	memset(payload, 0x55, sizeof(payload));

	csp_packet_t * first = make_sfp_packet(0, 100, payload, sizeof(payload));

	write_ctx_t wctx = { .fail_after = 1, .fail_err = CSP_ERR_NOMEM };
	const csp_sfp_recv_t user = { .write = write_cb, .data = &wctx };

	int rc = csp_sfp_recv_fp(conn, &user, 20, first);

	ck_assert_int_eq(rc, CSP_ERR_NOMEM);
	ck_assert_int_eq(wctx.call_count, 1);

	close_test_conn(conn, free_buffers);
}
END_TEST

Suite * sfp_suite(void) {

	Suite * s = suite_create("SFP");
	TCase * tc = tcase_create("recv_fp");

	tcase_set_timeout(tc, 5);
	tcase_add_test(tc, test_sfp_recv_mid_stream_timeout_returns_timedout);
	tcase_add_test(tc, test_sfp_recv_multi_fragment_timeout_via_queue);
	tcase_add_test(tc, test_sfp_recv_complete_multi_fragment_succeeds);
	tcase_add_test(tc, test_sfp_recv_first_read_timeout);
	tcase_add_test(tc, test_sfp_recv_write_error_preserved);
	suite_add_tcase(s, tc);

	return s;
}
