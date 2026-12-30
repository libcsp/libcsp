#include <check.h>
#include <endian.h>
#include <string.h>
#include "../include/csp/csp.h"
#include "../include/csp/csp_interface.h"

#define TEST_PORT 10

/* https://github.com/libcsp/libcsp/issues/764
 *
 * If csp_bind() was called without csp_listen(), the socket rx_queue
 * was never created and the router crashed with a NULL pointer
 * dereference when a packet arrived for the socket.
 *
 * Connection-less sockets have no listen step, so they accept
 * packets from csp_bind().  Connection-oriented sockets accept
 * connections from csp_listen(), and the router drops packets
 * arriving before that.
 *
 * The tests send a packet to the local address (0) so it is routed
 * through the loopback interface into the router FIFO, then run
 * csp_route_work() to process it.
 */

static void send_to_self(void) {

	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);

	packet->length = 1;
	packet->data[0] = 0xAA;

	csp_sendto(CSP_PRIO_NORM, 0, TEST_PORT, CSP_ANY, 0, packet);
}

START_TEST(test_bind_no_listen_conn_less_764)
{
	static csp_socket_t sock = {0};

	csp_init();

	sock.opts = CSP_SO_CONN_LESS;
	ck_assert_int_eq(csp_bind(&sock, TEST_PORT), CSP_ERR_NONE);

	send_to_self();

	csp_route_work();

	/* The packet must be delivered even without csp_listen() */
	csp_packet_t * packet = csp_recvfrom(&sock, 0);
	ck_assert_ptr_nonnull(packet);
	ck_assert_int_eq(packet->data[0], 0xAA);
	csp_buffer_free(packet);
}
END_TEST

START_TEST(test_bind_no_listen_conn_764)
{
	static csp_socket_t sock = {0};

	csp_init();

	ck_assert_int_eq(csp_bind(&sock, TEST_PORT), CSP_ERR_NONE);

	send_to_self();

	/* Must not crash, the packet must be dropped until csp_listen() */
	csp_route_work();
	ck_assert_ptr_null(csp_accept(&sock, 0));

	/* After csp_listen(), the connection must be accepted */
	ck_assert_int_eq(csp_listen(&sock, 10), CSP_ERR_NONE);

	send_to_self();
	csp_route_work();

	csp_conn_t * conn = csp_accept(&sock, 0);
	ck_assert_ptr_nonnull(conn);

	csp_packet_t * packet = csp_read(conn, 0);
	ck_assert_ptr_nonnull(packet);
	ck_assert_int_eq(packet->data[0], 0xAA);
	csp_buffer_free(packet);
	csp_close(conn);
}
END_TEST

/* The loopback address (0) is reserved for the local node.  A packet
 * received on any other interface must not be able to use it as its
 * source or destination.  Otherwise a service reply to source 0 is sent
 * over the loopback interface back to the node itself, and two service
 * ports can keep answering each other forever. */
static csp_iface_t fake_iface = {
	.name = "FAKE",
};

static void inject_from_fake(uint16_t src, uint16_t dst) {

	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);

	packet->id.pri = CSP_PRIO_NORM;
	packet->id.src = src;
	packet->id.dst = dst;
	packet->id.sport = TEST_PORT;
	packet->id.dport = TEST_PORT;
	packet->id.flags = 0;
	packet->length = 1;
	packet->data[0] = 0xAA;

	csp_qfifo_write(packet, &fake_iface, NULL);
}

START_TEST(test_drop_external_loopback_addr)
{
	static csp_socket_t sock = {0};

	csp_init();
	fake_iface.drop = 0;

	sock.opts = CSP_SO_CONN_LESS;
	ck_assert_int_eq(csp_bind(&sock, TEST_PORT), CSP_ERR_NONE);

	/* Source and destination both loopback */
	inject_from_fake(0, 0);
	csp_route_work();
	ck_assert_ptr_null(csp_recvfrom(&sock, 0));

	/* Loopback destination only */
	inject_from_fake(5, 0);
	csp_route_work();
	ck_assert_ptr_null(csp_recvfrom(&sock, 0));

	/* Loopback source only, to a non-loopback destination */
	inject_from_fake(0, 5);
	csp_route_work();
	ck_assert_ptr_null(csp_recvfrom(&sock, 0));

	ck_assert_int_eq(fake_iface.drop, 3);

	/* Packets sent to self still go through the loopback interface */
	send_to_self();
	csp_route_work();
	csp_packet_t * packet = csp_recvfrom(&sock, 0);
	ck_assert_ptr_nonnull(packet);
	csp_buffer_free(packet);
}
END_TEST

#if (CSP_USE_RDP)
/* https://github.com/libcsp/libcsp/issues/1072
 *
 * A connection is found by address and ports only, so a packet with the
 * RDP flag could reach a connection opened without RDP, and the reverse.
 * An RDP SYN then queued a SYN/ACK for retransmission on a connection
 * without the RDP flag, and nothing ever freed it.  A packet without the
 * RDP flag was delivered to an RDP connection past the state machine.
 *
 * The tests use the same source port for both packets, so that they match
 * the same connection.
 */
#define TEST_SPORT 20

static void send_plain_to_self(void) {

	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);

	packet->length = 1;
	packet->data[0] = 0xAA;

	csp_sendto(CSP_PRIO_NORM, 0, TEST_PORT, TEST_SPORT, 0, packet);
}

static void send_rdp_syn_to_self(void) {

	/* Window size, connection timeout, packet timeout, delayed ACKs,
	 * ACK timeout and ACK delay count */
	const uint32_t options[] = {4, 10000, 1000, 1, 250, 2};
	/* Flags (SYN), sequence number and ACK number */
	const uint8_t header[] = {0x08, 0, 100, 0, 0};

	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);

	for (size_t i = 0; i < sizeof(options) / sizeof(options[0]); i++) {
		packet->data32[i] = htobe32(options[i]);
	}
	memcpy(&packet->data[sizeof(options)], header, sizeof(header));
	packet->length = sizeof(options) + sizeof(header);

	/* csp_sendto() does not support CSP_O_RDP, so keep the packet flags */
	packet->id.flags = CSP_FRDP;
	csp_sendto(CSP_PRIO_NORM, 0, TEST_PORT, TEST_SPORT, CSP_O_SAME, packet);
}

/* Route until the FIFO is empty, including replies looped back */
static void route_all(void) {

	while (csp_route_work() == CSP_ERR_NONE) {
	}
}

START_TEST(test_rdp_packet_on_plain_conn_1072)
{
	static csp_socket_t sock = {0};

	csp_init();

	ck_assert_int_eq(csp_bind(&sock, TEST_PORT), CSP_ERR_NONE);
	ck_assert_int_eq(csp_listen(&sock, 10), CSP_ERR_NONE);
	const int buffers = csp_buffer_remaining();

	send_plain_to_self();
	send_rdp_syn_to_self();
	route_all();

	/* The connection still works and only got the plain packet */
	csp_conn_t * conn = csp_accept(&sock, 0);
	ck_assert_ptr_nonnull(conn);
	csp_packet_t * packet = csp_read(conn, 0);
	ck_assert_ptr_nonnull(packet);
	ck_assert_int_eq(packet->data[0], 0xAA);
	csp_buffer_free(packet);
	ck_assert_ptr_null(csp_read(conn, 0));
	csp_close(conn);

	/* The SYN must not leave a SYN/ACK behind in the RDP TX queue */
	ck_assert_int_eq(csp_buffer_remaining(), buffers);
}
END_TEST

START_TEST(test_plain_packet_on_rdp_conn_1072)
{
	static csp_socket_t sock = {0};

	csp_init();

	ck_assert_int_eq(csp_bind(&sock, TEST_PORT), CSP_ERR_NONE);
	ck_assert_int_eq(csp_listen(&sock, 10), CSP_ERR_NONE);

	send_rdp_syn_to_self();
	route_all();
	ck_assert_ptr_null(csp_accept(&sock, 0));
	const int buffers = csp_buffer_remaining();

	/* The handshake is not complete, so the connection must not be
	 * accepted because of a plain packet */
	send_plain_to_self();
	route_all();
	ck_assert_ptr_null(csp_accept(&sock, 0));
	ck_assert_int_eq(csp_buffer_remaining(), buffers);
}
END_TEST
#endif

Suite * route_suite(void) {
	Suite *s = suite_create("route");

	TCase *tc = tcase_create("route");
	tcase_add_test(tc, test_bind_no_listen_conn_less_764);
	tcase_add_test(tc, test_bind_no_listen_conn_764);
	tcase_add_test(tc, test_drop_external_loopback_addr);
#if (CSP_USE_RDP)
	tcase_add_test(tc, test_rdp_packet_on_plain_conn_1072);
	tcase_add_test(tc, test_plain_packet_on_rdp_conn_1072);
#endif

	suite_add_tcase(s, tc);

	return s;
}
