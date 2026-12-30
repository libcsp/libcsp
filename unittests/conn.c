#include <check.h>
#include <string.h>
#include "../include/csp/csp.h"

#if (CSP_HAVE_STDIO)
#define CANARY 0x55

/* https://github.com/libcsp/libcsp/issues/1092
 *
 * The remaining size, which includes the terminating NUL, was passed to
 * strncat() as is. strncat() adds the NUL on top of that, so a truncated
 * table was terminated one byte past the end of the buffer.
 */
START_TEST(test_conn_print_table_str_1092)
{
	/* Room for all 10 lines of at most 99 characters */
	char full[1024] = "";
	char buf[sizeof(full) + 1];

	csp_init();

	ck_assert_int_eq(csp_conn_print_table_str(full, sizeof(full)), CSP_ERR_NONE);
	const size_t full_len = strlen(full);
	ck_assert_uint_gt(full_len, 0);

	/* The line length depends on how %p is printed, so try every size */
	for (size_t size = 0; size <= full_len + 1; size++) {
		const size_t expected_len = (size > 0) ? size - 1 : 0;

		memset(buf, CANARY, sizeof(buf));
		buf[0] = '\0';

		ck_assert_int_eq(csp_conn_print_table_str(buf, size), CSP_ERR_NONE);

		/* Truncated to fit, terminated, and nothing written after the NUL */
		ck_assert_mem_eq(buf, full, expected_len);
		ck_assert_int_eq(buf[expected_len], '\0');
		ck_assert_int_eq(buf[expected_len + 1], CANARY);
	}
}
END_TEST
#endif

Suite * conn_suite(void)
{
	Suite *s;
	TCase *tc_print;

	s = suite_create("Connection");

	tc_print = tcase_create("print");
#if (CSP_HAVE_STDIO)
	tcase_add_test(tc_print, test_conn_print_table_str_1092);
#endif
	suite_add_tcase(s, tc_print);

	return s;
}
