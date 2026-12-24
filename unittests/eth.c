#include <check.h>
#include <stdlib.h>
#include <string.h>

#include <csp/csp.h>
#include <csp/csp_buffer.h>
#include <csp/csp_id.h>
#include <csp/interfaces/csp_if_eth.h>

#include "csp_test.h"

/* #1058: one-byte segments mean the first segment is shorter than the CSP header. csp_eth_rx must
 * not read past the received frame, and must reassemble the whole frame. Each segment is a heap
 * copy of exactly the received length, so AddressSanitizer reports any read past it. */
START_TEST(test_eth_rx_split_header)
{
	csp_conf.version = _i;
	csp_init();

	csp_eth_interface_data_t ifdata;
	memset(&ifdata, 0, sizeof(ifdata));
	csp_iface_t iface;
	memset(&iface, 0, sizeof(iface));
	iface.name = "ETH";
	iface.addr = 1;
	iface.interface_data = &ifdata;

	const uint16_t frame_length = csp_id_get_header_size() + 2;

	for (uint16_t offset = 0; offset < frame_length; offset++) {
		/* Ethernet + EFP header (22 bytes), then one payload byte: seg_size 1, packet_length frame_length. */
		uint8_t wire[23];
		memset(wire, 0, sizeof(wire));
		wire[12] = 0x88;
		wire[13] = 0xb5;
		wire[18] = 0x00;
		wire[19] = 0x01;
		wire[20] = (uint8_t)(frame_length >> 8);
		wire[21] = (uint8_t)(frame_length & 0xff);
		wire[22] = (uint8_t)offset;

		csp_eth_header_t * frame = malloc(sizeof(wire));
		ck_assert_ptr_nonnull(frame);
		memcpy(frame, wire, sizeof(wire));

		ck_assert_int_eq(csp_eth_rx(&iface, frame, sizeof(wire), NULL), CSP_ERR_NONE);
		free(frame);
	}
}
END_TEST

/* A short first segment has no usable id, so it must not take a reserved buffer. With every
 * ordinary buffer in use, csp_eth_rx must drop it and return, not panic in csp_buffer_get_always. */
START_TEST(test_eth_rx_short_first_segment_pool_exhausted)
{
	csp_conf.version = _i;
	csp_init();

	csp_eth_interface_data_t ifdata;
	memset(&ifdata, 0, sizeof(ifdata));
	csp_iface_t iface;
	memset(&iface, 0, sizeof(iface));
	iface.name = "ETH";
	iface.addr = 1;
	iface.interface_data = &ifdata;

	csp_packet_t * held[1024];
	unsigned int held_count = 0;
	while (held_count < 1024) {
		csp_packet_t * p = csp_buffer_get(0);
		if (p == NULL) {
			break;
		}
		held[held_count++] = p;
	}

	const uint16_t frame_length = csp_id_get_header_size() + 2;
	uint8_t wire[23];
	memset(wire, 0, sizeof(wire));
	wire[12] = 0x88;
	wire[13] = 0xb5;
	wire[19] = 0x01;
	wire[20] = (uint8_t)(frame_length >> 8);
	wire[21] = (uint8_t)(frame_length & 0xff);
	wire[22] = 0x42;

	csp_eth_header_t * frame = malloc(sizeof(wire));
	ck_assert_ptr_nonnull(frame);
	memcpy(frame, wire, sizeof(wire));
	ck_assert_int_eq(csp_eth_rx(&iface, frame, sizeof(wire), NULL), CSP_ERR_INVAL);
	free(frame);

	for (unsigned int i = 0; i < held_count; i++) {
		csp_buffer_free(held[i]);
	}
}
END_TEST

Suite * eth_suite(void) {
	Suite * suite = suite_create("ETH");
	TCase * tc = tcase_create("receive");

	/* Run once for CSP v1 and once for CSP v2. */
	tcase_add_test_csp_v1_v2(tc, test_eth_rx_split_header);
	tcase_add_test_csp_v1_v2(tc, test_eth_rx_short_first_segment_pool_exhausted);
	suite_add_tcase(suite, tc);

	return suite;
}
