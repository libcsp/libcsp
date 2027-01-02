#include "csp_posix_helper.h"

#include <csp/csp.h>
#include <csp/csp_debug.h>
#include <csp/csp_hooks.h>
#include <pthread.h>
#include <unistd.h>
#ifdef __QNX__
#include <spawn.h>
#include <sys/sysmgr.h>
extern char ** environ;
#else
#include <sys/reboot.h>
#endif

int example_allow_reboot = 0;

/* Replace the library hooks, so that running an example, e.g. in CI,
 * does not sync, reboot or halt the host unless asked to */
void csp_reboot_hook(void) {
	if (!example_allow_reboot) {
		csp_print("Reboot request ignored: the examples no longer reboot by default.\n"
		          "Run csp_server with --allow-reboot to reboot the host.\n");
		return;
	}
#ifdef __QNX__
	sync();
	sysmgr_reboot();
#else
	sync();
	reboot(RB_AUTOBOOT);
#endif
}

void csp_shutdown_hook(void) {
	if (!example_allow_reboot) {
		csp_print("Shutdown request ignored: the examples no longer halt by default.\n"
		          "Run csp_server with --allow-reboot to halt the host.\n");
		return;
	}
#ifdef __QNX__
	char arg0[] = "shutdown";
	char arg1[] = "-b";
	char * const argv[] = {arg0, arg1, NULL};
	posix_spawnattr_t attr;
	pid_t pid;

	sync();
	if (posix_spawnattr_init(&attr) != 0) {
		return;
	}
	(void)posix_spawnattr_setxflags(&attr, POSIX_SPAWN_NOZOMBIE);
	(void)posix_spawnp(&pid, arg0, NULL, &attr, argv, environ);
	(void)posix_spawnattr_destroy(&attr);
#else
	sync();
	reboot(RB_HALT_SYSTEM);
#endif
}

int csp_pthread_create(void * (*routine)(void *)) {

	pthread_attr_t attributes;
	pthread_t handle;
	int ret;

	if (pthread_attr_init(&attributes) != 0) {
		return CSP_ERR_NOMEM;
	}
	/* no need to join with thread to free its resources */
	pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);

	ret = pthread_create(&handle, &attributes, routine, NULL);
	pthread_attr_destroy(&attributes);

	if (ret != 0) {
		return ret;
	}

	return CSP_ERR_NONE;
}

static void * task_router(void * param) {

	(void)param;

	/* Here there be routing */
	while (1) {
		csp_route_work();
	}

	return NULL;
}

int router_start(void) {
	return csp_pthread_create(task_router);
}
