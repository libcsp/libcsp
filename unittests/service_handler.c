#include <check.h>
#include <string.h>

#include <csp/csp.h>
#include <csp/csp_iflist.h>

#include "csp_test.h"

#define NODE_ADDR 1
#define PEER_ADDR 2

/* Replies sent by the service handler */
static struct {
	int count;
	csp_id_t id;
} reply;

static int capture_reply(csp_iface_t * iface, uint16_t via, csp_packet_t * packet, int from_me) {

	(void)iface;
	(void)via;
	(void)from_me;

	reply.count++;
	reply.id = packet->id;
	csp_buffer_free(packet);

	return CSP_ERR_NONE;
}

static csp_iface_t test_iface = {
	.name = "TEST",
	.addr = NODE_ADDR,
	.nexthop = capture_reply,
	.is_default = 1,
};

static void handle_request(uint8_t dport, uint8_t sport) {

	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);

	packet->id.pri = CSP_PRIO_NORM;
	packet->id.src = PEER_ADDR;
	packet->id.dst = NODE_ADDR;
	packet->id.dport = dport;
	packet->id.sport = sport;
	packet->id.flags = 0;
	packet->length = 4;
	memset(packet->data, 0, packet->length);

	reply.count = 0;
	csp_service_handler(packet);
}

/* The service handler of the other node takes a reply to a service port as a
 * new request.  If it answers that one too, a single packet can keep the two
 * nodes answering each other. */
START_TEST(test_no_reply_to_service_port)
{
	static const uint8_t services[] = {CSP_PING, CSP_MEMFREE, CSP_BUF_FREE, CSP_UPTIME};

	csp_conf.version = _i;
	csp_init();
	csp_iflist_add(&test_iface);
	const int buffers_before = csp_buffer_remaining();

	for (size_t i = 0; i < sizeof(services); i++) {
		for (uint8_t sport = CSP_CMP; sport <= CSP_UPTIME; sport++) {
			handle_request(services[i], sport);
			ck_assert_int_eq(reply.count, 0);
			ck_assert_int_eq(csp_buffer_remaining(), buffers_before);
		}
	}
}
END_TEST

/* A connection-less client can send from an application port, and a
 * connection sends from a port above CSP_PORT_MAX_BIND.  Both get a reply. */
START_TEST(test_reply_to_client_port)
{
	static const uint8_t client_ports[] = {CSP_UPTIME + 1, CSP_PORT_MAX_BIND + 1};

	csp_conf.version = _i;
	csp_init();
	csp_iflist_add(&test_iface);
	const int buffers_before = csp_buffer_remaining();

	for (size_t i = 0; i < sizeof(client_ports); i++) {
		handle_request(CSP_PING, client_ports[i]);
		ck_assert_int_eq(reply.count, 1);
		ck_assert_uint_eq(reply.id.dst, PEER_ADDR);
		ck_assert_uint_eq(reply.id.dport, client_ports[i]);
		ck_assert_uint_eq(reply.id.sport, CSP_PING);
		ck_assert_int_eq(csp_buffer_remaining(), buffers_before);
	}
}
END_TEST

Suite * service_handler_suite(void) {
	Suite * suite = suite_create("service handler");
	TCase * tc = tcase_create("reply");

	tcase_add_test_csp_v1_v2(tc, test_no_reply_to_service_port);
	tcase_add_test_csp_v1_v2(tc, test_reply_to_client_port);
	suite_add_tcase(suite, tc);

	return suite;
}
