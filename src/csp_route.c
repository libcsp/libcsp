#include <csp/csp.h>

#include <stdlib.h>

#include <csp/csp_crc32.h>
#include <endian.h>
#include <csp/arch/csp_time.h>
#include <csp/arch/csp_queue.h>
#include <csp/crypto/csp_hmac.h>
#include <csp/csp_id.h>

#include "csp_port.h"
#include "csp_conn.h"
#include "csp_io.h"
#include "csp_promisc.h"
#include "csp_qfifo.h"
#include "csp_dedup.h"
#include "csp_rdp.h"
#include <csp/csp_debug.h>
#include <csp/csp_hooks.h>
#include <csp/csp_iflist.h>
#include <csp/interfaces/csp_if_lo.h>
#include "csp_macro.h"

/**
 * Check supported packet options
 * @param iface pointer to incoming interface
 * @param packet pointer to packet
 * @return CSP_ERR_NONE is all options are supported, CSP_ERR_NOTSUP if not
 */
static int csp_route_check_options(csp_iface_t * iface, csp_packet_t * packet) {
	/* Avoid compiler warnings about unused parameter */
	(void)iface;
	(void)packet;

#if (CSP_USE_HMAC == 0)
	/* Drop HMAC packets */
	if (packet->id.flags & CSP_FHMAC) {
		csp_dbg_errno = CSP_DBG_ERR_UNSUPPORTED;
		iface->autherr++;
		return CSP_ERR_NOTSUP;
	}
#endif

#if (CSP_USE_RDP == 0)
	/* Drop RDP packets */
	if (packet->id.flags & CSP_FRDP) {
		csp_dbg_errno = CSP_DBG_ERR_UNSUPPORTED;
		iface->rx_error++;
		return CSP_ERR_NOTSUP;
	}
#endif
	return CSP_ERR_NONE;
}

/**
 * Helper function to decrypt, check auth and CRC32
 * @param security_opts either socket_opts or conn_opts
 * @param iface pointer to incoming interface
 * @param packet pointer to packet
 * @return #CSP_ERR_NONE on success, otherwise an error code.
 */
static int csp_route_security_check(uint32_t security_opts, csp_iface_t * iface, csp_packet_t * packet) {


	/* CRC32 verified packet */
	if (packet->id.flags & CSP_FCRC32) {
		/* Verify CRC32 (does not include header for backwards compatibility with csp1.x) */
		if (csp_crc32_verify(packet) != CSP_ERR_NONE) {
			iface->rx_error++;
			return CSP_ERR_CRC32;
		}
	} else if (security_opts & CSP_SO_CRC32REQ) {
		iface->rx_error++;
		return CSP_ERR_CRC32;
	}

#if (CSP_USE_HMAC)
	/* HMAC authenticated packet */
	if (packet->id.flags & CSP_FHMAC) {
		/* Verify HMAC (does not include header for backwards compatibility with csp1.x) */
		if (csp_hmac_verify(packet, false) != CSP_ERR_NONE) {
			/* HMAC failed */
			iface->autherr++;
			return CSP_ERR_HMAC;
		}
	} else if (security_opts & CSP_SO_HMACREQ) {
		iface->autherr++;
		return CSP_ERR_HMAC;
	}
#endif

#if (CSP_USE_RDP)
	/* RDP packet */
	if (!(packet->id.flags & CSP_FRDP)) {
		if (security_opts & CSP_SO_RDPREQ) {
			iface->rx_error++;
			return CSP_ERR_INVAL;
		}
	}
#endif

	return CSP_ERR_NONE;
}


__weak void csp_input_hook(csp_iface_t * iface, csp_packet_t * packet) {
	csp_print_packet("INP: S %u, D %u, Dp %u, Sp %u, Pr %u, Fl 0x%02X, Sz %" PRIu16 " VIA: %s, Tms %u\n",
				   packet->id.src, packet->id.dst, packet->id.dport,
				   packet->id.sport, packet->id.pri, packet->id.flags, packet->length, iface->name, csp_get_ms());
}

/* Deliver the packet to a bound callback, if any.  Returns true if
 * the port is served by a callback and the packet was consumed. */
static bool csp_route_deliver_callback(csp_iface_t * iface, csp_packet_t * packet) {

	csp_callback_t callback = csp_port_get_callback(packet->id.dport);
	if (callback == NULL) {
		return false;
	}

	if (csp_route_security_check(CSP_SO_CRC32REQ, iface, packet) != CSP_ERR_NONE) {
		csp_buffer_free(packet);
		return true;
	}

	callback(packet);
	return true;
}

/* Deliver the packet to a connection-less socket.  The socket is the
 * endpoint, so delivery terminates here. */
static void csp_route_deliver_conn_less(csp_socket_t * socket, csp_packet_t * packet) {

	if (csp_queue_enqueue(socket->rx_queue, &packet, 0) != CSP_QUEUE_OK) {
		csp_dbg_conn_ovf++;
		csp_buffer_free(packet);
		return;
	}
}

/* Deliver the packet to a connection.  The connection is the
 * endpoint: an existing connection, when given, was matched by
 * identifier (client or server side), otherwise the socket acts as
 * the factory for a new server-side connection, which is posted to
 * the socket rx_queue for csp_accept(). */
static void csp_route_deliver_connection(csp_conn_t * conn, csp_socket_t * socket, csp_packet_t * packet) {

	/* If this is an incoming packet on a new connection */
	if (conn == NULL) {

		/* New incoming connection accepted */
		csp_id_t idout;
		idout.pri = packet->id.pri;
		idout.src = packet->id.dst;
		idout.dst = packet->id.src;
		idout.dport = packet->id.sport;
		idout.sport = packet->id.dport;
		idout.flags = packet->id.flags;

		/* Create connection */
		conn = csp_conn_new(packet->id, idout, CONN_SERVER);

		if (!conn) {
			csp_dbg_conn_out++;
			csp_buffer_free(packet);
			return;
		}

		/* Store the socket queue and options */
		conn->dest_socket = socket;
		conn->opts = socket->opts;
	}

#if (CSP_USE_RDP)
	/* Connections are found by address and ports only. Drop the packet if
	 * just one of the two uses RDP: the RDP state and queued packets of a
	 * connection without the RDP flag are never cleaned up, and a packet
	 * without it would bypass the state machine of an RDP connection. */
	if ((packet->id.flags & CSP_FRDP) != (conn->idin.flags & CSP_FRDP)) {
		csp_buffer_free(packet);
		return;
	}

	/* Pass packet to RDP module */
	if (packet->id.flags & CSP_FRDP) {
		bool close_connection = csp_rdp_new_packet(conn, packet);
		if (close_connection) {
			csp_close(conn);
		}
		return;
	}
#endif

	/* Otherwise, enqueue directly */
	if (csp_conn_enqueue_packet(conn, packet) != CSP_ERR_NONE) {
		csp_dbg_conn_ovf++;
		csp_buffer_free(packet);
		return;
	}

	/* Try to queue up the new connection pointer */
	if (conn->dest_socket != NULL) {
		if (csp_queue_enqueue(conn->dest_socket->rx_queue, &conn, 0) != CSP_QUEUE_OK) {
			csp_dbg_conn_ovf++;
			csp_close(conn);
			return;
		}

		/* Ensure that this connection will not be posted to this socket again */
		conn->dest_socket = NULL;
	}
}

int csp_route_work(void) {

	csp_qfifo_t input;
	csp_packet_t * packet;
	csp_socket_t * socket;

#if (CSP_USE_RDP)
	/* Check connection timeouts (currently only for RDP) */
	csp_conn_check_timeouts();
#endif

	/* Get next packet to route */
	if (csp_qfifo_read(&input) != CSP_ERR_NONE) {
		return CSP_ERR_TIMEDOUT;
	}

	packet = input.packet;
	if (packet == NULL) {
		return CSP_ERR_TIMEDOUT;
	}

	csp_input_hook(input.iface, packet);

	/* Count the message */
	input.iface->rx++;
	input.iface->rxbytes += packet->length;

	/* The loopback address is reserved for the local node. A packet
	 * received on any other interface must not use it as source or
	 * destination, otherwise replies are looped back to the node itself */
	if ((input.iface != &csp_if_lo) &&
	    ((packet->id.src == csp_if_lo.addr) || (packet->id.dst == csp_if_lo.addr))) {
		input.iface->drop++;
		csp_buffer_free(packet);
		return CSP_ERR_NONE;
	}

	/* The packet is to me, if the address matches that of any interface,
	 * or the address matches the broadcast address of the incoming interface */
	int is_to_me = ((csp_iflist_get_by_addr(packet->id.dst) != NULL ||
	                (csp_id_is_broadcast(packet->id.dst, input.iface))) ||
				    (csp_addr_is_alias(packet->id.dst)));

	/* Deduplication */
	if ((csp_conf.dedup == CSP_DEDUP_ALL) ||
		(is_to_me && (csp_conf.dedup == CSP_DEDUP_INCOMING)) ||
		((!is_to_me) && (csp_conf.dedup == CSP_DEDUP_FWD))) {
		if (csp_dedup_is_duplicate(packet)) {
			/* Discard packet */
			input.iface->drop++;
			csp_buffer_free(packet);
			return CSP_ERR_NONE;
		}
	}

	/* Here there be promiscuous mode */
#if (CSP_USE_PROMISC)
	csp_promisc_add(packet);
#endif

	/* If the message is not to me, route the message to the correct interface */
	if (!is_to_me) {

		/* Otherwise, actually send the message */
		csp_send_direct(&packet->id, packet, input.iface);
		return CSP_ERR_NONE;

	}

	/* Discard packets with unsupported options */
	if (csp_route_check_options(input.iface, packet) != CSP_ERR_NONE) {
		csp_buffer_free(packet);
		return CSP_ERR_NONE;
	}

	/* Callback delivery */
	if (csp_route_deliver_callback(input.iface, packet)) {
		return CSP_ERR_NONE;
	}

	/* Socket delivery */
	socket = csp_port_get_socket(packet->id.dport);

	/* Connection-less sockets are ready from csp_bind(),
	 * connection-oriented ones from csp_listen() */
	if (socket != NULL && !csp_socket_is_ready_to_receive(socket)) {
		csp_buffer_free(packet);
		return CSP_ERR_NONE;
	}

	/* Resolve the endpoint: an existing connection first, otherwise
	 * the bound socket.  Drop the packet if neither exists. */
	csp_conn_t * conn = csp_conn_find_existing(&packet->id);

	if (conn == NULL && socket == NULL) {
		csp_buffer_free(packet);
		return CSP_ERR_NONE;
	}

	/* Security check with the endpoint options */
	uint32_t opts = conn ? conn->opts : socket->opts;
	if (csp_route_security_check(opts, input.iface, packet) != CSP_ERR_NONE) {
		csp_buffer_free(packet);
		return CSP_ERR_NONE;
	}

	/* The packet itself does not tell connection-less from
	 * connection-oriented; only the bound socket does.  Without a
	 * conn-less socket, the connection pool is the last possible
	 * match. */
	if (socket != NULL && csp_socket_is_conn_less(socket)) {
		/* Connection-less delivery, the socket is the endpoint */
		csp_route_deliver_conn_less(socket, packet);
	} else {
		/* Connection-oriented delivery, a connection is the
		 * endpoint and the socket, when present, only accepts new
		 * connections */
		csp_route_deliver_connection(conn, socket, packet);
	}

	return CSP_ERR_NONE;
}
