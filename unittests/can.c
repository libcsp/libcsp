#include <check.h>

#include <csp/arch/csp_time.h>
#include <csp/csp.h>

#include "../src/interfaces/csp_if_can_pbuf.h"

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

Suite * can_suite(void) {
	Suite * suite = suite_create("CAN");
	TCase * tc = tcase_create("reassembly");

	tcase_add_test(tc, test_can_pbuf_cleanup_consecutive_expiry);
	suite_add_tcase(suite, tc);

	return suite;
}
