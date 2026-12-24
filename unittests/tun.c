#include <check.h>

#include <csp/csp.h>
#include <csp/csp_id.h>
#include <csp/csp_iflist.h>
#include <csp/csp_hooks.h>
#include <csp/interfaces/csp_if_tun.h>

#include "../src/csp_qfifo.h"

#define TUN_SRC 9
#define TUN_DST 10

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

static int crypto_length;

int csp_crypto_encrypt(uint8_t * msg_begin, uint8_t msg_len, uint8_t * ciphertext_out) {
	(void)msg_begin;
	(void)msg_len;
	(void)ciphertext_out;
	return crypto_length;
}

int csp_crypto_decrypt(uint8_t * ciphertext_in, uint8_t ciphertext_len, uint8_t * msg_out) {
	(void)ciphertext_in;
	(void)ciphertext_len;
	(void)msg_out;
	return crypto_length;
}

/* Send one packet through the tunnel while the crypto hook returns length. */
static void tun_run(uint16_t dst, int length, bool accepted) {
	static csp_if_tun_conf_t conf = {.tun_src = TUN_SRC, .tun_dst = TUN_DST};
	static csp_iface_t iface;

	csp_init();
	csp_if_tun_init(&iface, &conf);
	iface.rx_error = 0;
	iface.tx_error = 0;
	crypto_length = length;

	const int buffers_before = csp_buffer_remaining();
	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);
	packet->length = 32;
	packet->id.dst = dst;
	ck_assert_int_eq(iface.nexthop(&iface, CSP_NO_VIA_ADDRESS, packet, 1), CSP_ERR_NONE);

	const bool incoming = dst == TUN_SRC;
	ck_assert_uint_eq(iface.rx_error, incoming && !accepted);
	ck_assert_uint_eq(iface.tx_error, !incoming && !accepted);
	if (accepted) {
		csp_qfifo_t input;
		ck_assert_int_eq(csp_qfifo_read(&input), CSP_ERR_NONE);
		ck_assert_ptr_eq(input.iface, &iface);
		csp_buffer_free(input.packet);
	}
	ck_assert_int_eq(csp_buffer_remaining(), buffers_before);
	csp_iflist_remove(&iface);
}

/* frame_length is 16 bits, so the result and the header must fit in it */
START_TEST(test_tun_encrypt_length) {
	csp_conf.version = _i;
	const int max_length = MIN(CSP_BUFFER_SIZE, UINT16_MAX - csp_id_get_header_size());

	tun_run(2, 0, true);
	tun_run(2, max_length, true);
	tun_run(2, -1, false);
	tun_run(2, max_length + 1, false);
}
END_TEST

START_TEST(test_tun_decrypt_length) {
	csp_conf.version = _i;
	const int header_size = csp_id_get_header_size();
	const int max_length = MIN(CSP_BUFFER_SIZE + header_size, UINT16_MAX);

	tun_run(TUN_SRC, header_size, true);
	tun_run(TUN_SRC, max_length, true);
	tun_run(TUN_SRC, header_size - 1, false);
	tun_run(TUN_SRC, max_length + 1, false);
}
END_TEST

Suite * tun_suite(void) {
	Suite * s = suite_create("tun");
	TCase * tc = tcase_create("length");

	tcase_add_loop_test(tc, test_tun_encrypt_length, 1, 3);
	tcase_add_loop_test(tc, test_tun_decrypt_length, 1, 3);
	suite_add_tcase(s, tc);

	return s;
}
