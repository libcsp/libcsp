#pragma once

/* Let reboot and shutdown requests reboot or halt the host */
extern int example_allow_reboot;

int router_start(void);
int csp_pthread_create(void * (*routine)(void *));
