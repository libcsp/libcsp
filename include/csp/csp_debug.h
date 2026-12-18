/****************************************************************************
 * **File:** csp/csp_debug.h
 *
 * **Description:** NEW DEBUG API
 *
 * Based on counters, and error numbers.
 * This gets rid of a lot of verbose debugging strings while
 * still maintaining the same level of debug capabilities.
 *
 * .. note:: We choose to ignore atomic access to the counters right now.
 *   1) Most of the access to these happens single threaded (router task) or within ISR (driver RX)
 *   2) Having accurate error counters is NOT a priority. They are only there for debugging purposes.
 *   3) Not all compilers have support for <stdatomic.h> yet.
 *
 ****************************************************************************/
#pragma once

#include "csp/autoconfig.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif


/** Failed attempts to dequeue a packet buffer. */
extern uint8_t csp_dbg_buffer_out;

/** Connection allocation failures. */
extern uint8_t csp_dbg_conn_out;

/** Queue overflows while receiving packets or accepting connections. */
extern uint8_t csp_dbg_conn_ovf;

/** No-route counter. Currently unused. */
extern uint8_t csp_dbg_conn_noroute;

/** Transaction replies with an unexpected length. */
extern uint8_t csp_dbg_inval_reply;

/** Last general error code. */
extern uint8_t csp_dbg_errno;
#define CSP_DBG_ERR_CORRUPT_BUFFER 1
#define CSP_DBG_ERR_MTU_EXCEEDED 2
#define CSP_DBG_ERR_ALREADY_FREE 3
#define CSP_DBG_ERR_REFCOUNT 4
#define CSP_DBG_ERR_INVALID_RTABLE_ENTRY 6
#define CSP_DBG_ERR_UNSUPPORTED 7
#define CSP_DBG_ERR_INVALID_BIND_PORT 8
#define CSP_DBG_ERR_PORT_ALREADY_IN_USE 9
#define CSP_DBG_ERR_ALREADY_CLOSED 10
#define CSP_DBG_ERR_INVALID_POINTER 11
#define CSP_DBG_ERR_CLOCK_SET_FAIL 12

/** Last CAN error code. */
extern uint8_t csp_dbg_can_errno;
#define CSP_DBG_CAN_ERR_FRAME_LOST 1
#define CSP_DBG_CAN_ERR_RX_OVF 2
#define CSP_DBG_CAN_ERR_RX_OUT 3
#define CSP_DBG_CAN_ERR_SHORT_BEGIN 4
#define CSP_DBG_CAN_ERR_INCOMPLETE 5
#define CSP_DBG_CAN_ERR_UNKNOWN 6

/** Ethernet error code. Currently unused. */
extern uint8_t csp_dbg_eth_errno;
#define CSP_DBG_ETH_ERR_FRAME_LOST 1
#define CSP_DBG_ETH_ERR_RX_OVF 2
#define CSP_DBG_ETH_ERR_RX_OUT 3
#define CSP_DBG_ETH_ERR_SHORT_BEGIN 4
#define CSP_DBG_ETH_ERR_INCOMPLETE 5
#define CSP_DBG_ETH_ERR_UNKNOWN 6

/** RDP logging level. Set to 1 for errors or 2 for errors and protocol messages. */
extern uint8_t csp_dbg_rdp_print;

/** Set to a nonzero value to print packets. */
extern uint8_t csp_dbg_packet_print;

/* Helper macros for toggled printf */
void csp_print_func(const char * fmt, ...);

/* Compile time disable all printout from CSP */
#if (CSP_ENABLE_CSP_PRINT)
#define csp_print(...) csp_print_func(__VA_ARGS__);
#else
#define csp_print(...) do { if(0) csp_print_func(__VA_ARGS__); /* avoids unused-parameter compiler errors */ } while(0)
#endif

#define csp_rdp_error(format, ...) { if (csp_dbg_rdp_print >= 1) { csp_print("\033[31m" format "\033[0m", ##__VA_ARGS__); }}
#define csp_rdp_protocol(format, ...) { if (csp_dbg_rdp_print >= 2) { csp_print("\033[34m" format "\033[0m", ##__VA_ARGS__); }}
#define csp_print_packet(format, ...) { if (csp_dbg_packet_print >= 1) { csp_print("\033[32m" format "\033[0m", ##__VA_ARGS__); }}

#ifdef __cplusplus
}
#endif
