#include <check.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <csp/csp.h>
#include <csp/csp_iflist.h>
#include <csp/csp_yaml.h>

#define IFACE(name) "- {name: " name ", driver: tun, source: 1, destination: 2, addr: 1, netmask: 8}\n"

static void yaml_init_from_string(const char * config) {

	char filename[] = "/tmp/csp_yaml_XXXXXX";
	int fd = mkstemp(filename);
	ck_assert_int_ge(fd, 0);
	FILE * file = fdopen(fd, "w");
	ck_assert_ptr_nonnull(file);
	ck_assert_int_ge(fputs(config, file), 0);
	ck_assert_int_eq(fclose(file), 0);

	csp_init();
	csp_yaml_init(filename, NULL);
	unlink(filename);
}

START_TEST(test_yaml_valid)
{
	yaml_init_from_string(IFACE("A") IFACE("B"));

	ck_assert_ptr_nonnull(csp_iflist_get_by_name("A"));
	ck_assert_ptr_nonnull(csp_iflist_get_by_name("B"));
}
END_TEST

/* https://github.com/libcsp/libcsp/issues/1047 */
static const char * const invalid_configs[] = {
	"[]\n",
	"[a]\n",
	"[a, b]\n",
	"[name]\n",
	"- name: [a]\n",
	"- name: {a: b}\n",
	"- &a name: *a\n",
	"- name: A\n  - driver: tun\n",
	"- name: \"A\n",
};

START_TEST(test_yaml_invalid)
{
	yaml_init_from_string(invalid_configs[_i]);
}
END_TEST

static const char * const valid_then_invalid_configs[] = {
	IFACE("A") "- name: [B]\n" IFACE("C"),
	IFACE("A") "- a\n- b\n" IFACE("C"),
	IFACE("A") "- ? {a: b}\n  : c\n" IFACE("C"),
};

/* Interfaces in front of the invalid part are kept */
START_TEST(test_yaml_valid_then_invalid)
{
	yaml_init_from_string(valid_then_invalid_configs[_i]);

	ck_assert_ptr_nonnull(csp_iflist_get_by_name("A"));
	ck_assert_ptr_null(csp_iflist_get_by_name("C"));
}
END_TEST

Suite * yaml_suite(void) {

	Suite * s = suite_create("YAML");

	TCase * tc_init = tcase_create("init");
	tcase_add_test(tc_init, test_yaml_valid);
	tcase_add_loop_test(tc_init, test_yaml_invalid, 0, sizeof(invalid_configs) / sizeof(invalid_configs[0]));
	tcase_add_loop_test(tc_init, test_yaml_valid_then_invalid, 0,
						sizeof(valid_then_invalid_configs) / sizeof(valid_then_invalid_configs[0]));
	suite_add_tcase(s, tc_init);

	return s;
}
