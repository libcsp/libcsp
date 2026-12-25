#include <stdio.h>
#include <string.h>
#include <inttypes.h>

#include <csp/csp.h>
#include <csp/csp_debug.h>
#include <csp/csp_id.h>
#include <csp/csp_iflist.h>
#include <csp/interfaces/csp_if_lo.h>
#include "csp/autoconfig.h"

/* Longest accepted entry, "address/netmask interface via", including extra white space */
#define CSP_RTABLE_ENTRY_MAX 100

static int csp_rtable_parse(const char * rtable, int dry_run) {

	int valid_entries = 0;

	/* Copy and parse one entry at a time, so the length of the whole table is not limited */
	const char * entry = rtable + strspn(rtable, ",");
	size_t entry_len = strcspn(entry, ",");
	while (entry_len > 1) {
		char str[CSP_RTABLE_ENTRY_MAX + 1];
		if (entry_len >= sizeof(str)) {
			csp_dbg_errno = CSP_DBG_ERR_INVALID_RTABLE_ENTRY;
			return CSP_ERR_INVAL;
		}
		memcpy(str, entry, entry_len);
		str[entry_len] = 0;

		unsigned int address, via;
		int netmask;
		char name[CSP_IFLIST_NAME_MAX] = {0};
		if (sscanf(str, "%u/%d %9s %u", &address, &netmask, name, &via) == 4) {
		} else if (sscanf(str, "%u/%d %9s", &address, &netmask, name) == 3) {
			via = CSP_NO_VIA_ADDRESS;
		} else if (sscanf(str, "%u %9s %u", &address, name, &via) == 3) {
			netmask = csp_id_get_host_bits();
		} else if (sscanf(str, "%u %9s", &address, name) == 2) {
			netmask = csp_id_get_host_bits();
			via = CSP_NO_VIA_ADDRESS;
		} else {
			// invalid entry
			name[0] = 0;
		}
		name[sizeof(name) - 1] = 0;

		csp_iface_t * ifc = csp_iflist_get_by_name(name);
		if ((address > csp_id_get_max_nodeid()) || (netmask > (int)csp_id_get_host_bits()) || (ifc == NULL)) {
			csp_dbg_errno = CSP_DBG_ERR_INVALID_RTABLE_ENTRY; 
			return CSP_ERR_INVAL;
		}

		if (dry_run == 0) {
			int res = csp_rtable_set(address, netmask, ifc, via);
			if (res != CSP_ERR_NONE) {
				csp_dbg_errno = CSP_DBG_ERR_INVALID_RTABLE_ENTRY;
				return res;
			}
		}
		valid_entries++;

		entry += entry_len;
		entry += strspn(entry, ",");
		entry_len = strcspn(entry, ",");
	}

	return valid_entries;
}

int csp_rtable_load(const char * rtable) {
	return csp_rtable_parse(rtable, 0);
}

int csp_rtable_check(const char * rtable) {
	return csp_rtable_parse(rtable, 1);
}



typedef struct {
	char * buffer;
	size_t len;
	size_t maxlen;
	int error;
} csp_rtable_save_ctx_t;

static bool csp_rtable_save_route(void * vctx, csp_route_t * route) {
	csp_rtable_save_ctx_t * ctx = vctx;

	// Do not save loop back interface
	if (strcmp(route->iface->name, CSP_IF_LOOPBACK_NAME) == 0) {
		return true;
	}

	const char * sep = (ctx->len == 0) ? "" : ",";

	char mask_str[10];
	if (route->netmask != csp_id_get_host_bits()) {
		snprintf(mask_str, sizeof(mask_str), "/%u", route->netmask);
	} else {
		mask_str[0] = 0;
	}
	char via_str[10];
	if (route->via != CSP_NO_VIA_ADDRESS) {
		snprintf(via_str, sizeof(via_str), " %u", route->via);
	} else {
		via_str[0] = 0;
	}
	size_t remain_buf_size = ctx->maxlen - ctx->len;
	int res = snprintf(ctx->buffer + ctx->len, remain_buf_size,
					   "%s%u%s %s%s", sep, route->address, mask_str, route->iface->name, via_str);
	if ((res < 0) || (res >= (int)(remain_buf_size))) {
		ctx->error = CSP_ERR_NOMEM;
		return false;
	}
	ctx->len += res;
	return true;
}

int csp_rtable_save(char * buffer, size_t maxlen) {
	csp_rtable_save_ctx_t ctx = {.len = 0, .buffer = buffer, .maxlen = maxlen, .error = CSP_ERR_NONE};
	buffer[0] = 0;
	csp_rtable_iterate(csp_rtable_save_route, &ctx);
	return ctx.error;
}
