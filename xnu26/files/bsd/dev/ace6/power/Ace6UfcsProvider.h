/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_PROVIDER_STATE_H
#define ACE6_UFCS_PROVIDER_STATE_H

#include <sys/ace6_ufcs_provider.h>
#include "../adsp/Ace6UfcsWire.h"

enum ace6_ufcs_provider_phase {
	UFCS_PROVIDER_IDLE, UFCS_PROVIDER_QUEUED, UFCS_PROVIDER_ISSUED,
	UFCS_PROVIDER_READY, UFCS_PROVIDER_CANCELLED,
};

/* Callers serialize all operations. An open may serve at most one request,
 * including when that request is cancelled before its response arrives. */
struct ace6_ufcs_provider {
	enum ace6_ufcs_provider_phase phase;
	struct ace6_ufcs_session_id session;
	struct ace6_ufcs_provider_reply reply;
	bool open, issued, exit_read;
};

static inline void
ace6_ufcs_provider_clear(struct ace6_ufcs_provider *p)
{
	ace6_ufcs_clear(&p->reply, sizeof(p->reply));
	p->session = (struct ace6_ufcs_session_id){ 0 };
	p->phase = UFCS_PROVIDER_IDLE;
}

static inline bool
ace6_ufcs_provider_queue(struct ace6_ufcs_provider *p, struct ace6_ufcs_session_id session)
{
	if (!p->open || p->issued || p->phase != UFCS_PROVIDER_IDLE ||
	    !ace6_ufcs_same_session(session, session)) return false;
	p->phase = UFCS_PROVIDER_QUEUED;
	p->session = session;
	return true;
}

static inline void
ace6_ufcs_provider_close(struct ace6_ufcs_provider *p)
{
	if (p->phase == UFCS_PROVIDER_QUEUED || p->phase == UFCS_PROVIDER_ISSUED)
		p->phase = UFCS_PROVIDER_CANCELLED;
	p->open = p->issued = p->exit_read = false;
}

static inline bool
ace6_ufcs_provider_issue(struct ace6_ufcs_provider *p, struct ace6_ufcs_provider_command *command)
{
	if (!p->open || p->phase != UFCS_PROVIDER_QUEUED || p->issued) return false;
	/* GET_AUTH_DATA, 4-byte little-endian provider index 0. */
	*command = (struct ace6_ufcs_provider_command){ .bytes = { 1, 0, 0, 0, 4 } };
	p->issued = true;
	p->phase = UFCS_PROVIDER_ISSUED;
	return true;
}

static inline bool
ace6_ufcs_provider_submit(struct ace6_ufcs_provider *p, const struct ace6_ufcs_provider_reply *reply)
{
	if (!p->open || p->phase != UFCS_PROVIDER_ISSUED || !p->issued) return false;
	p->reply = *reply;
	p->phase = UFCS_PROVIDER_READY;
	return true;
}

static inline bool
ace6_ufcs_provider_take(struct ace6_ufcs_provider *p, struct ace6_ufcs_session_id session,
    struct ace6_ufcs_provider_reply *reply)
{
	if (p->phase != UFCS_PROVIDER_READY || !ace6_ufcs_same_session(p->session, session)) return false;
	*reply = p->reply;
	ace6_ufcs_provider_clear(p);
	return true;
}

#endif
