#include "../../csp_semaphore.h"

#include <FreeRTOS.h>
#include <semphr.h>

#include <csp/csp_debug.h>
#include <csp/csp.h>

#if 1


/* Only RDP uses this semaphore. A post wakes the task that waits now.
 * If no task waits, the post is kept in `pending` and the next wait
 * returns at once. So CSP never notifies a task that has stopped
 * waiting, and no post is lost between a state check and a wait.
 *
 * The scheduler is suspended, not a critical section, around the
 * shared fields, because FreeRTOS calls are not allowed in a critical
 * section. This is enough: only tasks call these functions, not ISRs. */

void csp_bin_sem_init(csp_bin_sem_t * sem) {
	sem->waiter = NULL;
	sem->pending = false;
}

int csp_bin_sem_wait(csp_bin_sem_t * sem, unsigned int timeout) {

	vTaskSuspendAll();
	if (sem->pending) {
		sem->pending = false;
		(void)xTaskResumeAll();
		return CSP_SEMAPHORE_OK;
	}
	sem->waiter = xTaskGetCurrentTaskHandle();
	(void)xTaskResumeAll();

	if (timeout != CSP_MAX_TIMEOUT) {
		timeout = timeout / portTICK_PERIOD_MS;
	}
	uint32_t notified = ulTaskNotifyTake(pdTRUE, timeout);

	vTaskSuspendAll();
	sem->waiter = NULL;
	(void)xTaskResumeAll();

	/* Collect any notification delivered between the take and waiter cleanup. */
	if (ulTaskNotifyTake(pdTRUE, 0) != 0) {
		notified = 1;
	}

	if (notified >= 1) {
		return CSP_SEMAPHORE_OK;
	}
	return CSP_SEMAPHORE_ERROR;
}

int csp_bin_sem_post(csp_bin_sem_t * sem) {

	vTaskSuspendAll();
	if (sem->waiter != NULL) {
		xTaskNotifyGive(sem->waiter);
	} else {
		sem->pending = true;
	}
	(void)xTaskResumeAll();
	return CSP_SEMAPHORE_OK;
}

#else

void csp_bin_sem_init(csp_bin_sem_t * sem) {
	xSemaphoreCreateBinaryStatic((StaticQueue_t *) sem);
	xSemaphoreGive((QueueHandle_t) sem);
}

int csp_bin_sem_wait(csp_bin_sem_t * sem, unsigned int timeout) {

	if (timeout != CSP_MAX_TIMEOUT) {
		timeout = timeout / portTICK_PERIOD_MS;
	}
	if (xSemaphoreTake((QueueHandle_t) sem, timeout) == pdPASS) {
		return CSP_SEMAPHORE_OK;
	}
	return CSP_SEMAPHORE_ERROR;
}

int csp_bin_sem_post(csp_bin_sem_t * sem) {

	if (xSemaphoreGive((QueueHandle_t) sem) == pdPASS) {
		return CSP_SEMAPHORE_OK;
	}
	return CSP_SEMAPHORE_ERROR;
}

#endif
