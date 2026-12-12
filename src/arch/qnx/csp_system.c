/*
 * System hooks for QNX. Used instead of csp_system.c, which depends on
 * Linux only interfaces (sysinfo(), reboot(), linux/reboot.h).
 */

#include <csp/csp_hooks.h>
#include "csp_macro.h"

#include <spawn.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/sysmgr.h>

extern char ** environ;

/*
 * On QNX the process manager reports the amount of free system RAM as the
 * size of the /proc directory, so a stat() is all that is needed. The value
 * matches the FreeMem figure printed by "pidin info".
 */
uint32_t csp_memfree_hook(void) {
	struct stat st;

	if (stat("/proc", &st) != 0 || st.st_size <= 0) {
		return 0;
	}
	if ((uint64_t)st.st_size > UINT32_MAX) {
		return UINT32_MAX;
	}
	return (uint32_t)st.st_size;
}

unsigned int csp_ps_hook(csp_packet_t * packet) {
	(void)packet; /* Avoid compiler warnings about unused parameter */
	return 0;
}

/*
 * sysmgr_reboot() asks the process manager to restart the system. The caller
 * needs the PROCMGR_AID_REBOOT ability, which root has by default. Without it
 * the call fails and the node keeps running.
 */
__weak void csp_reboot_hook(void) {
	sync();
	sysmgr_reboot();
}

/*
 * QNX has no libc call to power the machine off. The supported route is the
 * shutdown utility, which walks the running processes before stopping the
 * system ("-b": shut down, do not reboot). POSIX_SPAWN_NOZOMBIE avoids
 * leaving a zombie behind if shutdown exits without stopping the system.
 */
__weak void csp_shutdown_hook(void) {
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
}
