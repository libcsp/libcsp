#include <check.h>
#include <string.h>

#include <csp/csp.h>
#include <csp/interfaces/csp_if_kiss.h>

#include "../src/csp_qfifo.h"

static int kiss_loopback_tx(void * driver_data, const uint8_t * data, size_t len) {
	csp_kiss_rx(driver_data, data, len, NULL);
	return CSP_ERR_NONE;
}

/* #854: The closing FEND takes no space in a full receive buffer. */
START_TEST(test_kiss_rx_full_buffer)
{
	csp_kiss_interface_data_t ifdata = {.tx_func = kiss_loopback_tx};
	csp_iface_t iface = {.interface_data = &ifdata, .driver_data = &iface};

	csp_conf.version = _i;
	csp_init();
	const int buffers_before = csp_buffer_remaining();

	uint8_t payload[CSP_BUFFER_SIZE - (CSP_ENABLE_KISS_CRC ? sizeof(uint32_t) : 0)];
	memset(payload, 0x5a, sizeof(payload));
	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);
	packet->length = sizeof(payload);
	memcpy(packet->data, payload, sizeof(payload));

	ck_assert_int_eq(csp_kiss_tx(&iface, CSP_NO_VIA_ADDRESS, packet, 1), CSP_ERR_NONE);
	ck_assert_uint_eq(iface.rx_error, 0);

	csp_qfifo_t input;
	ck_assert_int_eq(csp_qfifo_read(&input), CSP_ERR_NONE);
	ck_assert_ptr_eq(input.iface, &iface);
	ck_assert_ptr_nonnull(input.packet);
	ck_assert_uint_eq(input.packet->length, sizeof(payload));
	ck_assert_mem_eq(input.packet->data, payload, sizeof(payload));
	csp_buffer_free(input.packet);
	ck_assert_int_eq(csp_buffer_remaining(), buffers_before);
}
END_TEST

Suite * kiss_suite(void) {
	Suite * suite = suite_create("KISS");
	TCase * tc = tcase_create("receive");

	/* Run with both CSP header sizes. */
	tcase_add_loop_test(tc, test_kiss_rx_full_buffer, 1, 3);
	suite_add_tcase(suite, tc);

	return suite;
}
