#include <check.h>
#include <string.h>

#include "../include/csp/csp.h"
#include "../include/csp/csp_sfp.h"

/* https://github.com/libcsp/libcsp/issues/1091
 *
 * csp_sfp_send() set CSP_FFRAG on conn->idout while fragmenting and
 * never cleared it, so every later packet sent on the same connection
 * was also marked as an SFP fragment.  The receiver then stripped the
 * last 8 bytes of non-SFP traffic and parsed them as an SFP header.
 *
 * These tests send over the loopback interface to a socket bound on
 * the same node, then check that a normal packet sent afterwards on
 * the same connection does not carry CSP_FFRAG.
 */

#define PAYLOAD_SIZE 20
#define MTU 8

static const uint8_t payload[PAYLOAD_SIZE] = "0123456789ABCDEFGHIJ";

static int read_payload(uint8_t * buffer, uint32_t size, uint32_t offset, void * data) {
	(void)data;
	memcpy(buffer, payload + offset, size);
	return CSP_ERR_NONE;
}

static int read_payload_fail_second(uint8_t * buffer, uint32_t size, uint32_t offset, void * data) {
	if (offset > 0) {
		return CSP_ERR_INVAL;
	}
	return read_payload(buffer, size, offset, data);
}

static void route_all(void) {
	while (csp_route_work() == CSP_ERR_NONE) {
	}
}

static csp_conn_t * setup_client(csp_socket_t * sock, uint8_t port) {

	csp_init();

	ck_assert_int_eq(csp_bind(sock, port), CSP_ERR_NONE);
	ck_assert_int_eq(csp_listen(sock, 10), CSP_ERR_NONE);

	csp_conn_t * client = csp_connect(CSP_PRIO_NORM, 0, port, 1000, CSP_O_NONE);
	ck_assert_ptr_nonnull(client);

	return client;
}

/* Drain the fragments, asserting each one carries CSP_FFRAG, and
 * return the accepted server-side connection. */
static csp_conn_t * accept_and_drain_fragments(csp_socket_t * sock, int expected_fragments) {

	route_all();

	csp_conn_t * server = csp_accept(sock, 0);
	ck_assert_ptr_nonnull(server);

	int fragments = 0;
	csp_packet_t * packet;
	while ((packet = csp_read(server, 0)) != NULL) {
		ck_assert(packet->id.flags & CSP_FFRAG);
		fragments++;
		csp_buffer_free(packet);
	}
	ck_assert_int_eq(fragments, expected_fragments);

	return server;
}

static void assert_normal_packet_has_no_ffrag(csp_conn_t * client, csp_conn_t * server) {

	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);
	memcpy(packet->data, "hello", 5);
	packet->length = 5;

	csp_send(client, packet);
	route_all();

	packet = csp_read(server, 0);
	ck_assert_ptr_nonnull(packet);
	ck_assert(!(packet->id.flags & CSP_FFRAG));
	ck_assert_int_eq(packet->length, 5);
	ck_assert_mem_eq(packet->data, "hello", 5);
	csp_buffer_free(packet);
}

START_TEST(test_sfp_send_clears_ffrag_1091)
{
	static csp_socket_t sock = {0};
	csp_conn_t * client = setup_client(&sock, 12);

	const csp_sfp_read_t user = {.data = NULL, .read = read_payload};
	ck_assert_int_eq(csp_sfp_send(client, &user, PAYLOAD_SIZE, MTU, 0), CSP_ERR_NONE);

	/* 20 bytes at an MTU of 8 is three fragments. */
	csp_conn_t * server = accept_and_drain_fragments(&sock, 3);

	assert_normal_packet_has_no_ffrag(client, server);

	csp_close(client);
	csp_close(server);
}
END_TEST

START_TEST(test_sfp_send_error_clears_ffrag_1091)
{
	static csp_socket_t sock = {0};
	csp_conn_t * client = setup_client(&sock, 13);

	/* The first fragment is sent, reading the second one fails. */
	const csp_sfp_read_t user = {.data = NULL, .read = read_payload_fail_second};
	ck_assert_int_eq(csp_sfp_send(client, &user, PAYLOAD_SIZE, MTU, 0), CSP_ERR_INVAL);

	csp_conn_t * server = accept_and_drain_fragments(&sock, 1);

	assert_normal_packet_has_no_ffrag(client, server);

	csp_close(client);
	csp_close(server);
}
END_TEST

Suite * sfp_suite(void) {
	Suite * s = suite_create("sfp");

	TCase * tc = tcase_create("sfp");
	tcase_add_test(tc, test_sfp_send_clears_ffrag_1091);
	tcase_add_test(tc, test_sfp_send_error_clears_ffrag_1091);

	suite_add_tcase(s, tc);

	return s;
}
