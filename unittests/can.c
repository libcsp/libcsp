#include <check.h>

#include <csp/arch/csp_time.h>
#include <csp/csp.h>

#include "../src/interfaces/csp_if_can_pbuf.h"

static int unused_tx(void * driver_data, uint32_t id, const uint8_t * data, uint8_t dlc,
					 const csp_packet_t * packet) {
	(void)driver_data;
	(void)id;
	(void)data;
	(void)dlc;
	(void)packet;

	return CSP_ERR_NONE;
}

/* #959: Advancing prev to a freed packet left the next expired packet
 * linked to the last live packet when several expired in a row. */
START_TEST(test_can_pbuf_cleanup_consecutive_expiry)
{
	csp_can_interface_data_t ifdata = {0};
	csp_packet_t * packets[5];

	csp_init();
	const int buffers_before = csp_buffer_remaining();

	/* Keep both ends of the list live and expire the three middle packets. */
	for (int i = 4; i >= 0; i--) {
		packets[i] = csp_buffer_get(0);
		ck_assert_ptr_nonnull(packets[i]);
		packets[i]->next = ifdata.pbufs;
		ifdata.pbufs = packets[i];
	}
	const uint32_t now = csp_get_ms();
	packets[0]->last_used = now;
	packets[4]->last_used = now;
	for (int i = 1; i < 4; i++) {
		packets[i]->last_used = now - 2000U;
	}

	csp_can_pbuf_cleanup(&ifdata, NULL);

	ck_assert_ptr_eq(ifdata.pbufs, packets[0]);
	ck_assert_ptr_eq(packets[0]->next, packets[4]);
	ck_assert_ptr_null(packets[4]->next);
	ck_assert_int_eq(csp_buffer_remaining(), buffers_before - 2);

	csp_can_pbuf_free(&ifdata, packets[0], 1, NULL);
	csp_can_pbuf_free(&ifdata, packets[4], 1, NULL);
	ck_assert_ptr_null(ifdata.pbufs);
	ck_assert_int_eq(csp_buffer_remaining(), buffers_before);
}
END_TEST

/* A packet that lost its last frame must not be merged with the next packet
 * using the same CFP2 connection id. */
START_TEST(test_can_begin_discards_partial_packet)
{
	/* CSP 2.0 header extension: src 5, sport 20 and dport 11 or 12 */
	static const uint8_t partial[] = {0x00, 0x14, 0xb5, 0x00, 0xaa, 0xaa, 0xaa, 0xaa};
	static const uint8_t complete[] = {0x00, 0x14, 0xc5, 0x00, 0xee, 0xee, 0xee};
	static csp_can_interface_data_t ifdata = {
		.tx_func = unused_tx,
	};
	static csp_iface_t iface = {
		.addr = 10,
		.netmask = 8,
		.name = "CAN-test",
		.interface_data = &ifdata,
	};
	static csp_socket_t sock = {
		.opts = CSP_SO_CONN_LESS,
	};

	csp_conf.version = 2;
	csp_init();
	ck_assert_int_eq(csp_can_add_interface(&iface), CSP_ERR_NONE);
	ck_assert_int_eq(csp_bind(&sock, CSP_ANY), CSP_ERR_NONE);
	ck_assert_int_eq(csp_listen(&sock, 0), CSP_ERR_NONE);
	const int buffers_before = csp_buffer_remaining();

	const uint32_t begin = ((uint32_t)CSP_PRIO_NORM << CFP2_PRIO_OFFSET) |
						   ((uint32_t)iface.addr << CFP2_DST_OFFSET) |
						   ((uint32_t)5 << CFP2_SENDER_OFFSET) |
						   ((uint32_t)1 << CFP2_BEGIN_OFFSET);
	const uint32_t end = (uint32_t)1 << CFP2_END_OFFSET;

	ck_assert_int_eq(csp_can_rx(&iface, begin, partial, sizeof(partial), 0, NULL), CSP_ERR_NONE);
	ck_assert_int_eq(csp_can_rx(&iface, begin | end, complete, sizeof(complete), 0, NULL), CSP_ERR_NONE);

	ck_assert_int_eq(csp_route_work(), CSP_ERR_NONE);
	csp_packet_t * packet = csp_recvfrom(&sock, 0);
	ck_assert_ptr_nonnull(packet);
	ck_assert_uint_eq(packet->id.dport, 12);
	ck_assert_uint_eq(packet->length, 3);
	ck_assert_mem_eq(packet->data, &complete[4], 3);
	ck_assert_uint_eq(iface.frame, 1);

	csp_buffer_free(packet);
	ck_assert_int_eq(csp_buffer_remaining(), buffers_before);
}
END_TEST

Suite * can_suite(void) {
	Suite * suite = suite_create("CAN");
	TCase * tc = tcase_create("reassembly");

	tcase_add_test(tc, test_can_pbuf_cleanup_consecutive_expiry);
	tcase_add_test(tc, test_can_begin_discards_partial_packet);
	suite_add_tcase(suite, tc);

	return suite;
}
