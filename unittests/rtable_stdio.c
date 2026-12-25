#include <check.h>

#include <csp/csp.h>
#include <csp/csp_iflist.h>
#include <csp/csp_rtable.h>

#include <stdio.h>
#include <string.h>

#if (CSP_USE_RTABLE)

#define NUM_ROUTES 8

static csp_iface_t iface = {.name = "CAN"};

static void setup(void) {
	csp_conf.version = 2;
	csp_iflist_add(&iface);
	csp_rtable_free();
}

static void teardown(void) {
	csp_rtable_free();
	csp_iflist_remove(&iface);
}

/* 8 routes, 135 characters. Character 100 is inside the next hop of the sixth route. */
static void make_table(char * buf, size_t size) {
	size_t len = 0;
	for (unsigned int i = 0; i < NUM_ROUTES; i++) {
		len += snprintf(buf + len, size - len, "%s%u/8 CAN %u", (i == 0) ? "" : ",", 1024 + i * 64, 12340 + i);
	}
	ck_assert_uint_lt(len, size);
	ck_assert_uint_gt(len, 100);
}

static void check_routes(void) {
	for (unsigned int i = 0; i < NUM_ROUTES; i++) {
		csp_route_t * route = csp_rtable_find_route(1024 + i * 64);
		ck_assert_ptr_nonnull(route);
		ck_assert_uint_eq(route->address, 1024 + i * 64);
		ck_assert_uint_eq(route->via, 12340 + i);
	}
}

START_TEST(test_rtable_load_long_table) {
	char table[256];
	make_table(table, sizeof(table));

	ck_assert_int_eq(csp_rtable_check(table), NUM_ROUTES);
	ck_assert_int_eq(csp_rtable_load(table), NUM_ROUTES);
	check_routes();
}
END_TEST

/* What csp_rtable_save() writes must load back unchanged */
START_TEST(test_rtable_save_load_roundtrip) {
	char table[256];
	for (unsigned int i = 0; i < NUM_ROUTES; i++) {
		ck_assert_int_eq(csp_rtable_set(1024 + i * 64, 8, &iface, 12340 + i), CSP_ERR_NONE);
	}
	ck_assert_int_eq(csp_rtable_save(table, sizeof(table)), CSP_ERR_NONE);
	csp_rtable_free();

	ck_assert_int_eq(csp_rtable_load(table), NUM_ROUTES);
	check_routes();
}
END_TEST

START_TEST(test_rtable_load_rejects_bad_entry_late_in_table) {
	char table[256];
	make_table(table, sizeof(table));
	strcat(table, ",1 NOSUCHIF");

	ck_assert_int_eq(csp_rtable_check(table), CSP_ERR_INVAL);
}
END_TEST

START_TEST(test_rtable_load_rejects_oversized_entry) {
	char table[256];
	snprintf(table, sizeof(table), "1024/8 CAN%120s12", "");

	ck_assert_int_eq(csp_rtable_check(table), CSP_ERR_INVAL);
}
END_TEST

START_TEST(test_rtable_load_separators) {
	ck_assert_int_eq(csp_rtable_check(""), 0);
	ck_assert_int_eq(csp_rtable_check(","), 0);
	ck_assert_int_eq(csp_rtable_check("1 CAN"), 1);
	ck_assert_int_eq(csp_rtable_check(",1 CAN,,2/14 CAN 3,"), 2);
	ck_assert_int_eq(csp_rtable_check("1 CAN,\n"), 1);
}
END_TEST

#endif

Suite * rtable_stdio_suite(void) {
	Suite * s = suite_create("rtable_stdio");

#if (CSP_USE_RTABLE)
	TCase * tc = tcase_create("load");
	tcase_add_checked_fixture(tc, setup, teardown);
	tcase_add_test(tc, test_rtable_load_long_table);
	tcase_add_test(tc, test_rtable_save_load_roundtrip);
	tcase_add_test(tc, test_rtable_load_rejects_bad_entry_late_in_table);
	tcase_add_test(tc, test_rtable_load_rejects_oversized_entry);
	tcase_add_test(tc, test_rtable_load_separators);
	suite_add_tcase(s, tc);
#endif

	return s;
}
