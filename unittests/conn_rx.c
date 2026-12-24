/* Keep checks active in the default MinSizeRel build. */
#undef NDEBUG
#include <assert.h>

#include <csp/arch/csp_time.h>
#include "csp_conn.h"

static csp_conn_t * close_at_put;
static bool fail_put;

static csp_conn_t * open_client(void) {
	return csp_connect(CSP_PRIO_NORM, 1, 1, 0, CSP_O_NONE);
}

int __real_csp_queue_enqueue(csp_queue_handle_t, const void *, uint32_t);
int __wrap_csp_queue_enqueue(csp_queue_handle_t, const void *, uint32_t);

int __wrap_csp_queue_enqueue(csp_queue_handle_t queue, const void * value, uint32_t timeout) {
	if (close_at_put && queue == close_at_put->rx_queue) {
		/* Close after writer admission, immediately before the actual put. */
		csp_conn_t * conn = close_at_put;
		close_at_put = NULL;
		assert(csp_close(conn) == CSP_ERR_NONE);
		assert(open_client() == NULL);
		if (fail_put)
			return CSP_QUEUE_ERROR;
	}
	return __real_csp_queue_enqueue(queue, value, timeout);
}

static void check_reuse(csp_conn_t * conn, int buffers) {
	assert(csp_queue_size(conn->rx_queue) == 0);
	assert(csp_buffer_remaining() == buffers);
	assert(open_client() == conn);
	assert(csp_read(conn, 0) == NULL);
}

static void deliver(uint8_t value) {
	csp_packet_t * packet = csp_buffer_get(0);
	assert(packet);
	packet->length = 1;
	packet->data[0] = value;
	csp_sendto(CSP_PRIO_NORM, 0, 1, 23, CSP_O_NONE, packet);
	assert(csp_route_work() == CSP_ERR_NONE);
}

static void check_routing(int buffers) {
	static csp_socket_t socket;
	assert(csp_bind(&socket, 1) == CSP_ERR_NONE);
	assert(csp_listen(&socket, 1) == CSP_ERR_NONE);
	for (int i = 0; i < 100; i++) {
		deliver(42);
		csp_conn_t * server = csp_accept(&socket, 0);
		assert(server);
		deliver(43);
		assert(csp_accept(&socket, 0) == NULL);
		csp_packet_t * first = csp_read(server, 0);
		assert(first && first->length == 1 && first->data[0] == 42);
		csp_buffer_free(first);
		/* The second delivery must stay on this connection until close. */
		assert(csp_queue_size(server->rx_queue) == 1);
		assert(csp_close(server) == CSP_ERR_NONE);
		assert(server->state == CONN_CLOSED);
		assert(csp_buffer_remaining() == buffers);
	}
	assert(csp_socket_close(&socket) == CSP_ERR_NONE);
}

#if CSP_USE_RDP
static void check_deferred_close(int buffers) {
	/* Model a peer close already processed by the protocol. */
	csp_id_t id = {.dport = 2, .flags = CSP_FRDP};
	csp_conn_t * conn = csp_conn_new(id, id, CONN_SERVER);
	assert(conn);
	conn->dest_socket = NULL;
	conn->rdp.state = RDP_CLOSE_WAIT;
	conn->rdp.closed_by = CSP_RDP_CLOSED_BY_PROTOCOL;
	conn->rdp.conn_timeout = 10;
	csp_conn_publish(conn);

	assert(csp_close(conn) == CSP_ERR_NONE);
	assert(conn->state == CONN_OPEN);
	assert(csp_conn_enqueue_packet(conn, NULL) == CSP_ERR_NONE);
	csp_conn_t * pending = csp_conn_find_existing(&id);
	assert(pending == conn);

	/* Expire close-wait without sleeping while a lookup still owns a pin. */
	conn->timestamp = csp_get_ms() - conn->rdp.conn_timeout - 1;
	csp_conn_check_timeouts();
	assert(conn->rdp.state == RDP_CLOSED);
	assert(conn->state == CONN_CLOSING);
	assert(csp_queue_size(conn->rx_queue) == 1);
	csp_conn_rx_release(pending);
	assert(conn->state == CONN_CLOSED);
	assert(csp_queue_size(conn->rx_queue) == 0);
	assert(csp_buffer_remaining() == buffers);
}
#endif

int main(void) {
	csp_init();
	int buffers = csp_buffer_remaining();
	check_routing(buffers);
#if CSP_USE_RDP
	check_deferred_close(buffers);
#endif

	/* A partially initialized endpoint must be invisible to routing. */
	csp_id_t endpoint = {.dport = 1};
	csp_conn_t * initializing = csp_conn_new(endpoint, endpoint, CONN_SERVER);
	assert(initializing);
	assert(csp_conn_find_existing(&endpoint) == NULL);
	csp_conn_publish(initializing);
	assert(csp_conn_find_existing(&endpoint) == initializing);
	csp_conn_rx_release(initializing);
	/* Server matches still require both peer address and source port. */
	endpoint.src++;
	assert(csp_conn_find_existing(&endpoint) == NULL);
	endpoint.src--;
	endpoint.sport++;
	assert(csp_conn_find_existing(&endpoint) == NULL);
	assert(csp_close(initializing) == CSP_ERR_NONE);

	/* Occupy every other slot so allocation probes must try this slot. */
	csp_conn_t * clients[CSP_CONN_MAX];
	for (int i = 0; i < CSP_CONN_MAX; i++) {
		clients[i] = open_client();
		assert(clients[i]);
	}

	csp_conn_t * conn = clients[0];
	for (int attempt = 0; attempt < 2; attempt++) {
		csp_packet_t * packet = csp_buffer_get(0);
		assert(packet);
		fail_put = (attempt == 1);
		close_at_put = conn;
		int result = csp_conn_enqueue_packet(conn, packet);
		assert(close_at_put == NULL);
		if (fail_put) {
			assert(result == CSP_ERR_NOMEM);
			assert(csp_buffer_remaining() == buffers - 1);
			csp_buffer_free(packet);
		} else {
			assert(result == CSP_ERR_NONE);
		}
		check_reuse(conn, buffers);
	}

	/* A router lookup must keep the slot reserved until delivery ends. */
	csp_id_t id = conn->idin;
	/* Client replies, including broadcast replies, match by local port. */
	id.src++;
	id.sport++;
	assert(csp_conn_find_dport(id.dport) == conn);
	csp_conn_rx_release(conn);
	csp_conn_t * pending = csp_conn_find_existing(&id);
	assert(pending == conn);
	assert(csp_close(conn) == CSP_ERR_NONE);
	assert(open_client() == NULL);
	csp_packet_t * packet = csp_buffer_get(0);
	assert(packet);
	assert(csp_conn_enqueue_packet(pending, packet) != CSP_ERR_NONE);
	csp_buffer_free(packet);
	csp_conn_rx_release(pending);
	check_reuse(conn, buffers);

	for (int i = 0; i < CSP_CONN_MAX; i++)
		assert(csp_close(clients[i]) == CSP_ERR_NONE);
	assert(csp_buffer_remaining() == buffers);
	return 0;
}
