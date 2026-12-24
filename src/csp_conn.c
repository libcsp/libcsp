#include "csp/autoconfig.h"

#include "csp_conn.h"

#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

#include <csp/arch/csp_queue.h>
#include <csp/arch/csp_time.h>
#include <csp/csp_id.h>
#include <csp/csp_debug.h>
#include "csp_macro.h"
#include "csp_rdp_queue.h"
#include "csp_rdp.h"

/* Connection pool */
static csp_conn_t arr_conn[CSP_CONN_MAX] __noinit;

/* Used by csp_conn_allocate */
static atomic_uint csp_conn_last_given = 0;

static int csp_conn_flush_rx_queue(csp_conn_t * conn);

/* Never wait for a preempted writer. The last reference drains late
 * packets before making the slot available to another connection. */
void csp_conn_rx_release(csp_conn_t * conn) {
	/* The small ARM ports provide compare-exchange but not fetch-sub. */
	unsigned int refs = atomic_load(&conn->rx_refs);
	while (!atomic_compare_exchange_weak(&conn->rx_refs, &refs, refs - 1)) {
	}

	if (refs == 1) {
#if (CSP_USE_RDP)
		if (conn->idin.flags & CSP_FRDP) {
			csp_rdp_queue_flush(conn);
		}
#endif
		csp_conn_flush_rx_queue(conn);
		conn->state = CONN_CLOSED;
	}
}

static bool csp_conn_rx_acquire(csp_conn_t * conn) {
	unsigned int refs = atomic_load(&conn->rx_refs);
	do {
		if (!refs || conn->state != CONN_OPEN)
			return false;
	} while (!atomic_compare_exchange_weak(&conn->rx_refs, &refs, refs + 1));

	/* The slot may have closed or been recycled during the CAS.
	 * Only inspect endpoint fields after pinning an open slot. */
	if (conn->state == CONN_OPEN)
		return true;

	csp_conn_rx_release(conn);
	return false;
}

void csp_conn_check_timeouts(void) {
#if (CSP_USE_RDP)
	for (int i = 0; i < CSP_CONN_MAX; i++) {
		csp_conn_t * conn = &arr_conn[i];
		if (!conn->rx_rdp || !csp_conn_rx_acquire(conn))
			continue;

		if (conn->idin.flags & CSP_FRDP)
			csp_rdp_check_timeouts(conn);

		csp_conn_rx_release(conn);
	}
#endif
}

int csp_conn_enqueue_packet(csp_conn_t * conn, csp_packet_t * packet) {

	if (!conn)
		return CSP_ERR_INVAL;

	if (!csp_conn_rx_acquire(conn))
		return CSP_ERR_RESET;

	int result = csp_queue_enqueue(conn->rx_queue, &packet, 0);
	csp_conn_rx_release(conn);
	if (result != CSP_QUEUE_OK) {
		csp_dbg_conn_ovf++;
		return CSP_ERR_NOMEM;
	}

	return CSP_ERR_NONE;
}

void csp_conn_init(void) {

	for (int i = 0; i < CSP_CONN_MAX; i++) {
		csp_conn_t * conn = &arr_conn[i];

		conn->rx_refs = 0;
		conn->rx_dport = 0;
		conn->rx_sport = 0;
#if CSP_USE_RDP
		conn->rx_rdp = false;
#endif
		conn->sport_outgoing = CSP_PORT_MAX_BIND + 1 + i;
		conn->state = CONN_CLOSED;
		conn->idin.flags = 0;
		conn->rx_queue = csp_queue_create_static(CSP_CONN_RXQUEUE_LEN, sizeof(csp_packet_t *), conn->rx_queue_static_data, &conn->rx_queue_static);

#if (CSP_USE_RDP)
		csp_rdp_init(conn);
#endif
	}
}

csp_conn_t * csp_conn_find_dport(unsigned int dport) {

	for (int i = 0; i < CSP_CONN_MAX; i++) {
		csp_conn_t * conn = &arr_conn[i];

		if (conn->rx_dport != dport || !csp_conn_rx_acquire(conn))
			continue;

		if (conn->type == CONN_CLIENT && conn->idin.dport == dport)
			return conn;

		csp_conn_rx_release(conn);
	}

	return NULL;
}

csp_conn_t * csp_conn_find_existing(csp_id_t * id) {

	for (int i = 0; i < CSP_CONN_MAX; i++) {
		csp_conn_t * conn = &arr_conn[i];
		if (conn->rx_dport != id->dport ||
		    (conn->type == CONN_SERVER && conn->rx_sport != id->sport) ||
		    !csp_conn_rx_acquire(conn))
			continue;

		/* Clients accept broadcast replies from any source. Servers
		 * additionally match the peer address and source port. */
		if (conn->idin.dport == id->dport &&
		    (conn->type == CONN_CLIENT ||
		     (conn->idin.sport == id->sport && conn->idin.src == id->src)))
			return conn;

		csp_conn_rx_release(conn);
	}

	return NULL;
}

static int csp_conn_flush_rx_queue(csp_conn_t * conn) {

	csp_packet_t * packet;

	/* Flush packet queues */
	while (csp_queue_dequeue(conn->rx_queue, &packet, 0) == CSP_QUEUE_OK) {
		if (packet != NULL) {
			csp_buffer_free(packet);
		}
	}

	return CSP_ERR_NONE;
}

csp_conn_t * csp_conn_allocate(csp_conn_type_t type) {

	/* Search for free connection */
	csp_conn_t * conn = NULL;
	int i = csp_conn_last_given;
	for (int j = 0; j < CSP_CONN_MAX; j++) {
		i = (i + 1) % CSP_CONN_MAX;

		int expected = CONN_CLOSED;
		if (atomic_compare_exchange_strong(&arr_conn[i].state, &expected, CONN_INITIALIZING)) {
			conn = &arr_conn[i];
			csp_conn_last_given = i;
			break;
		}
	}

	if (conn == NULL) {
		csp_dbg_conn_out++;
		return NULL;
	}

	conn->rx_refs = 1;
	conn->timestamp = 0;
	conn->type = type;
	conn->idin.flags = 0;
	conn->idout.flags = 0;
	return conn;
}

csp_conn_t * csp_conn_new(csp_id_t idin, csp_id_t idout, csp_conn_type_t type) {

	/* Allocate connection structure */
	csp_conn_t * conn = csp_conn_allocate(type);

	if (conn) {
		/* No lock is needed here, because nobody else *
		 * has a reference to this connection yet.     */
		csp_id_copy(&conn->idin, &idin);
		csp_id_copy(&conn->idout, &idout);

		conn->timestamp = csp_get_ms();

		/* Ensure connection queue is empty */
		csp_conn_flush_rx_queue(conn);
	}

	return conn;
}

void csp_conn_publish(csp_conn_t * conn) {
	/* Publish immutable routing hints before OPEN. A stale match across
	 * reuse must still pass the full check after acquiring a reference. */
	conn->rx_dport = conn->idin.dport;
	conn->rx_sport = conn->idin.sport;
#if CSP_USE_RDP
	conn->rx_rdp = (conn->idin.flags & CSP_FRDP) != 0;
#endif
	conn->state = CONN_OPEN;
}

int csp_close(csp_conn_t * conn) {
	return csp_conn_close(conn, CSP_RDP_CLOSED_BY_USERSPACE);
}

int csp_conn_close(csp_conn_t * conn, uint8_t closed_by) {
	(void)closed_by; /* Avoid compiler warnings about unused parameter */

	if (conn == NULL) {
		return CSP_ERR_NONE;
	}

	if (!csp_conn_rx_acquire(conn)) {
		csp_dbg_errno = CSP_DBG_ERR_ALREADY_CLOSED;
		return CSP_ERR_NONE;
	}

#if (CSP_USE_RDP)
	/* Ensure RDP knows this connection is closing */
	if ((conn->idin.flags & CSP_FRDP) || (conn->idout.flags & CSP_FRDP)) {
		if (csp_rdp_close(conn, closed_by) == CSP_ERR_AGAIN) {
			csp_conn_rx_release(conn);
			return CSP_ERR_NONE;
		}
	}
#endif

	int expected = CONN_OPEN;
	if (atomic_compare_exchange_strong(&conn->state, &expected, CONN_CLOSING))
		csp_conn_rx_release(conn); /* Owner */

	csp_conn_rx_release(conn); /* This close operation */

	return CSP_ERR_NONE;
}

csp_conn_t * csp_connect(uint8_t prio, uint16_t dest, uint8_t dport, uint32_t timeout, uint32_t opts) {
	(void)timeout; /* Avoid compiler warnings about unused parameter */

	/* Force options on all connections */
	opts |= csp_conf.conn_dfl_so;

	/* Generate identifier */
	csp_id_t incoming_id = {0}, outgoing_id = {0};

	/* Use 0 as incoming id (this disables the input filter on destination node)
	 * This means that for this outgoing connection, we accept the answer coming to whatever address
	 * the outgoing interface has. CSP does not support "source address" on outgoing connections
	 * so the outgoing source address will be automatically applied after outgoing routing
	 * selects which interface the packet will leave from */
	incoming_id.dst = 0;
	outgoing_id.src = 0;

	incoming_id.pri = prio;
	outgoing_id.pri = prio;
	incoming_id.src = dest;
	outgoing_id.dst = dest;
	incoming_id.sport = dport;
	outgoing_id.dport = dport;
	incoming_id.flags = 0;
	outgoing_id.flags = 0;

	/* Set connection options */
	if (opts & CSP_O_NOCRC32) {
		opts &= ~CSP_O_CRC32;
	}

	if (opts & CSP_O_RDP) {
#if (CSP_USE_RDP)
		incoming_id.flags |= CSP_FRDP;
		outgoing_id.flags |= CSP_FRDP;
#else
		csp_dbg_errno = CSP_DBG_ERR_UNSUPPORTED;
		return NULL;
#endif
	}

	if (opts & CSP_O_HMAC) {
#if (CSP_USE_HMAC)
		outgoing_id.flags |= CSP_FHMAC;
		incoming_id.flags |= CSP_FHMAC;
#else
		csp_dbg_errno = CSP_DBG_ERR_UNSUPPORTED;
		return NULL;
#endif
	}

	if (opts & CSP_O_CRC32) {
		outgoing_id.flags |= CSP_FCRC32;
		incoming_id.flags |= CSP_FCRC32;
	}

	/* Find a new connection */
	csp_conn_t * conn = csp_conn_new(incoming_id, outgoing_id, CONN_CLIENT);
	if (conn == NULL) {
		return NULL;
	}

	/* Outgoing connections always use pre-defined source port */
	conn->idout.sport = conn->sport_outgoing;
	conn->idin.dport = conn->sport_outgoing;
	conn->dest_socket = NULL;

	/* Set connection options */
	conn->opts = opts;
	csp_conn_publish(conn);

#if (CSP_USE_RDP)
	/* Call Transport Layer connect */
	if (outgoing_id.flags & CSP_FRDP) {
		/* If the transport layer has failed to connect
		 * deallocate connection structure again and return NULL */
		if (csp_rdp_connect(conn) != CSP_ERR_NONE) {
			csp_close(conn);
			return NULL;
		}
	}
#endif

	/* We have a successful connection */
	return conn;
}

int csp_conn_dport(const csp_conn_t * conn) {

	return conn->idin.dport;
}

int csp_conn_sport(const csp_conn_t * conn) {

	return conn->idin.sport;
}

int csp_conn_dst(const csp_conn_t * conn) {

	return conn->idin.dst;
}

int csp_conn_src(const csp_conn_t * conn) {

	return conn->idin.src;
}

int csp_conn_flags(const csp_conn_t * conn) {

	return conn->idin.flags;
}

#if (CSP_ENABLE_CSP_PRINT)

void csp_conn_print_table(void) {

	for (unsigned int i = 0; i < CSP_CONN_MAX; i++) {
		__unused csp_conn_t * conn = &arr_conn[i];
		csp_print("[%02u %p] S:%u, %u -> %u, %u -> %u (%u) fl %x\r\n",
		          i, (void *)conn, conn->state, conn->idin.src, conn->idin.dst,
		          conn->idin.dport, conn->idin.sport, conn->sport_outgoing, conn->idin.flags);
#if (CSP_USE_RDP)
		if (conn->idin.flags & CSP_FRDP) {
			csp_print("\tRDP: S:%d (closed by 0x%x), rcv %u, snd %u, win %" PRIu32 "\n",
			          conn->rdp.state, conn->rdp.closed_by, conn->rdp.rcv_cur, conn->rdp.snd_una, conn->rdp.window_size);
		}
#endif
	}
}

#endif

#if (CSP_HAVE_STDIO)
#include <stdio.h> // snprintf

int csp_conn_print_table_str(char * str_buf, int str_size) {

	/* Display up to 10 connections */
	unsigned int start = (CSP_CONN_MAX > 10) ? (CSP_CONN_MAX - 10) : 0;

	for (unsigned int i = start; i < CSP_CONN_MAX; i++) {
		csp_conn_t * conn = &arr_conn[i];
		char buf[100];
		snprintf(buf, sizeof(buf), "[%02u %p] S:%u, %u -> %u, %u -> %u (%u)\n",
				 i, (void *)conn, conn->state, conn->idin.src, conn->idin.dst,
				 conn->idin.dport, conn->idin.sport, conn->sport_outgoing);

		strncat(str_buf, buf, str_size);
		if ((str_size -= strlen(buf)) <= 0) {
			break;
		}
	}

	return CSP_ERR_NONE;
}

#endif

const csp_conn_t * csp_conn_get_array(size_t * size) {
        *size = CSP_CONN_MAX;
        return arr_conn;
}

bool csp_conn_is_active(csp_conn_t *conn) {
	(void)conn; /* Avoid compiler warnings about unused parameter */

#if (CSP_USE_RDP)
	if ((conn->idin.flags & CSP_FRDP) || (conn->idout.flags & CSP_FRDP)) {
		/* This is for sure an RDP connection */
		return csp_rdp_conn_is_active(conn);
	}
#endif

	/* Non RDP connections are always "active" */
	return true;
}
