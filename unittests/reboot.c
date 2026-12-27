#include <check.h>
#include <endian.h>
#include <string.h>

#include <csp/csp.h>
#include <csp/csp_hooks.h>

static int reboot_count;
static int shutdown_count;

/* Replace the weak hooks of the library */
void csp_reboot_hook(void) {
	reboot_count++;
}

void csp_shutdown_hook(void) {
	shutdown_count++;
}

/* Hand a CSP_REBOOT request to the service handler.  The magic word is
 * always in the buffer, but only the first length bytes belong to the
 * packet. */
static void handle_reboot_request(uint32_t magic, uint16_t length) {

	csp_packet_t * packet = csp_buffer_get(0);
	ck_assert_ptr_nonnull(packet);

	const uint32_t magic_be = htobe32(magic);
	memcpy(packet->data, &magic_be, sizeof(magic_be));
	packet->length = length;
	packet->id.dport = CSP_REBOOT;

	reboot_count = 0;
	shutdown_count = 0;
	csp_service_handler(packet);
}

/* https://github.com/libcsp/libcsp/issues/1064 */
START_TEST(test_short_request_1064)
{
	csp_init();
	const int buffers_before = csp_buffer_remaining();

	for (uint16_t length = 0; length < sizeof(uint32_t); length++) {
		handle_reboot_request(CSP_REBOOT_MAGIC, length);
		ck_assert_int_eq(reboot_count, 0);
		ck_assert_int_eq(shutdown_count, 0);

		handle_reboot_request(CSP_REBOOT_SHUTDOWN_MAGIC, length);
		ck_assert_int_eq(reboot_count, 0);
		ck_assert_int_eq(shutdown_count, 0);
	}

	ck_assert_int_eq(csp_buffer_remaining(), buffers_before);
}
END_TEST

START_TEST(test_complete_request)
{
	csp_init();
	const int buffers_before = csp_buffer_remaining();

	handle_reboot_request(CSP_REBOOT_MAGIC, sizeof(uint32_t));
	ck_assert_int_eq(reboot_count, 1);
	ck_assert_int_eq(shutdown_count, 0);

	handle_reboot_request(CSP_REBOOT_SHUTDOWN_MAGIC, sizeof(uint32_t));
	ck_assert_int_eq(reboot_count, 0);
	ck_assert_int_eq(shutdown_count, 1);

	/* Not a magic word */
	handle_reboot_request(0, sizeof(uint32_t));
	ck_assert_int_eq(reboot_count, 0);
	ck_assert_int_eq(shutdown_count, 0);

	ck_assert_int_eq(csp_buffer_remaining(), buffers_before);
}
END_TEST

Suite * reboot_suite(void) {
	Suite * s = suite_create("reboot");

	TCase * tc = tcase_create("reboot");
	tcase_add_test(tc, test_short_request_1064);
	tcase_add_test(tc, test_complete_request);

	suite_add_tcase(s, tc);

	return s;
}
