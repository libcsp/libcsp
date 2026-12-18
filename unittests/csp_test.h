#pragma once

#include <check.h>

/**
 * Register a test to run once for CSP v1 and once for CSP v2.
 *
 * Check's START_TEST macro declares the loop index as the parameter _i.
 * The upper bound is exclusive, so _i takes the values 1 and 2.
 * Initialize CSP in the test body with the selected version.
 *
 *     const int version = _i;
 *     csp_conf.version = version;
 *     csp_init();
 */
static inline void tcase_add_test_csp_v1_v2(TCase * tc, const TTest * test) {
	tcase_add_loop_test(tc, test, 1, 3);
}
