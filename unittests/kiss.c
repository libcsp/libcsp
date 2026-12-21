#include <check.h>
#include <stdbool.h>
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

/* Capture everything passed to the driver, to verify both the encoded wire
 * format and how a frame is split into driver calls (writes). */
#define KISS_TX_MAX_CALLS 64
static struct {
	uint8_t data[CSP_BUFFER_SIZE * 2 + 8];
	size_t len;
	int calls;
	size_t chunk_len[KISS_TX_MAX_CALLS]; /* size of each driver call */
} tx_capture;

static int kiss_capture_tx(void * driver_data, const uint8_t * data, size_t len) {
	(void)driver_data;
	ck_assert_msg(tx_capture.len + len <= sizeof(tx_capture.data), "tx capture overflow");
	ck_assert_msg(tx_capture.calls < KISS_TX_MAX_CALLS, "too many tx calls");
	tx_capture.chunk_len[tx_capture.calls] = len;
	tx_capture.calls++;
	memcpy(&tx_capture.data[tx_capture.len], data, len);
	tx_capture.len += len;
	return CSP_ERR_NONE;
}

static csp_packet_t * kiss_make_packet(const uint8_t * payload, size_t len) {
	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);
	packet->length = (uint16_t)len;
	memcpy(packet->data, payload, len);
	return packet;
}

/* Unescaped bytes are handed to the driver as contiguous runs. A call boundary
 * may only occur at the frame delimiters or around an escape sequence. */
START_TEST(test_kiss_tx_batches_unescaped_bytes)
{
	csp_kiss_interface_data_t ifdata = {.tx_func = kiss_capture_tx};
	csp_iface_t iface = {.interface_data = &ifdata, .driver_data = &iface};

	csp_conf.version = _i;
	csp_init();

	uint8_t payload[32];
	for (size_t i = 0; i < sizeof(payload); i++) {
		payload[i] = (uint8_t)(i + 1);
	}

	tx_capture.len = 0;
	tx_capture.calls = 0;
	ck_assert_int_eq(csp_kiss_tx(&iface, CSP_NO_VIA_ADDRESS, kiss_make_packet(payload, sizeof(payload)), 1), CSP_ERR_NONE);

	/* Start marker and end marker are written on their own. */
	ck_assert_int_ge(tx_capture.calls, 3);
	ck_assert_uint_eq(tx_capture.chunk_len[0], 2);
	ck_assert_uint_eq(tx_capture.data[0], 0xC0);
	ck_assert_uint_eq(tx_capture.data[1], 0x00);
	ck_assert_uint_eq(tx_capture.chunk_len[tx_capture.calls - 1], 1);
	ck_assert_uint_eq(tx_capture.data[tx_capture.len - 1], 0xC0);

	/* The frame is delivered in far fewer calls than it has bytes, instead of
	 * one call per byte. */
	ck_assert_int_lt(tx_capture.calls, (int)(tx_capture.len / 2));

	/* A call boundary may only occur at the frame delimiters or around an
	 * escape sequence, never in the middle of a run of unescaped bytes. */
	size_t offset = 0;
	for (int i = 0; i < tx_capture.calls - 1; i++) {
		offset += tx_capture.chunk_len[i];
		if (offset == 2 || offset == tx_capture.len - 1) {
			continue; /* after the start marker / before the end marker */
		}
		bool at_escape_start = (tx_capture.data[offset] == 0xDB);
		bool after_escape = (tx_capture.data[offset - 1] == 0xDC) || (tx_capture.data[offset - 1] == 0xDD);
		ck_assert_msg(at_escape_start || after_escape, "unescaped run split at offset %zu", offset);
	}

	/* Interior FENDs must be escaped, and FESC must introduce a valid pair.
	 * The CRC trailer may legitimately contain bytes that need escaping. */
	for (size_t i = 2; i < tx_capture.len - 1; i++) {
		ck_assert_uint_ne(tx_capture.data[i], 0xC0);
		if (tx_capture.data[i] == 0xDB) {
			ck_assert_msg(i + 1 < tx_capture.len - 1, "incomplete escape sequence");
			i++;
			ck_assert(tx_capture.data[i] == 0xDC || tx_capture.data[i] == 0xDD);
		}
	}
}
END_TEST

/* Escaped bytes must still be escaped and round-trip through the decoder. */
START_TEST(test_kiss_tx_escaping_roundtrip)
{
	csp_kiss_interface_data_t ifdata = {.tx_func = kiss_capture_tx};
	csp_iface_t iface = {.interface_data = &ifdata, .driver_data = &iface};

	csp_conf.version = _i;
	csp_init();

	const uint8_t payload[] = {0x01, 0xC0, 0x02, 0xDB, 0x03, 0xC0, 0xDB};

	tx_capture.len = 0;
	tx_capture.calls = 0;
	ck_assert_int_eq(csp_kiss_tx(&iface, CSP_NO_VIA_ADDRESS, kiss_make_packet(payload, sizeof(payload)), 1), CSP_ERR_NONE);

	/* Each escaped byte is sent as FESC TFEND or FESC TFESC. */
	bool found_fend_escape = false;
	bool found_fesc_escape = false;
	for (size_t i = 2; i < tx_capture.len - 1; i++) {
		if (tx_capture.data[i] == 0xDB) {
			ck_assert(tx_capture.data[i + 1] == 0xDC || tx_capture.data[i + 1] == 0xDD);
			found_fend_escape |= (tx_capture.data[i + 1] == 0xDC);
			found_fesc_escape |= (tx_capture.data[i + 1] == 0xDD);
			i++; /* skip the escaped byte */
		}
	}
	ck_assert(found_fend_escape);
	ck_assert(found_fesc_escape);

	/* Feed the captured bytes back into the receiver. */
	csp_kiss_rx(&iface, tx_capture.data, tx_capture.len, NULL);

	csp_qfifo_t input;
	ck_assert_int_eq(csp_qfifo_read(&input), CSP_ERR_NONE);
	ck_assert_ptr_eq(input.iface, &iface);
	ck_assert_ptr_nonnull(input.packet);
	ck_assert_uint_eq(input.packet->length, sizeof(payload));
	ck_assert_mem_eq(input.packet->data, payload, sizeof(payload));
	csp_buffer_free(input.packet);
}
END_TEST

Suite * kiss_suite(void) {
	Suite * suite = suite_create("KISS");
	TCase * tc = tcase_create("kiss");

	/* Run with both CSP header sizes. */
	tcase_add_loop_test(tc, test_kiss_rx_full_buffer, 1, 3);
	tcase_add_loop_test(tc, test_kiss_tx_batches_unescaped_bytes, 1, 3);
	tcase_add_loop_test(tc, test_kiss_tx_escaping_roundtrip, 1, 3);
	suite_add_tcase(suite, tc);

	return suite;
}
