/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADSP_PMIC_H
#define ACE6_ADSP_PMIC_H

#include "Ace6PmicControl.h"
#include "Ace6UfcsWire.h"
#include "../power/Ace6UfcsControl.h"

enum ace6_ufcs_pdo_phase {
	UFCS_PDO_IDLE, UFCS_PDO_WAIT_READY, UFCS_PDO_WAIT_VOLTAGE_ACK,
	UFCS_PDO_SEND_CURRENT, UFCS_PDO_WAIT_CURRENT_ACK, UFCS_PDO_CONFIRM_CURRENT, UFCS_PDO_FINISHED,
};

struct ace6_ufcs_input_epoch {
	uint64_t input, role;
};

struct ace6_ufcs_pdo_transaction {
	struct ace6_ufcs_session_id session;
	struct ace6_ufcs_request request, acknowledged;
	struct ace6_ufcs_input_epoch voltage_epoch;
	uint64_t send_deadline; /* Absolute monotonic time in microseconds. */
	enum ace6_ufcs_pdo_phase phase;
	bool cancelled, refresh_needed, voltage_qualified;
	int result;
};

static inline bool
ace6_ufcs_same_input_epoch(struct ace6_ufcs_input_epoch a, struct ace6_ufcs_input_epoch b)
{
	return a.input == b.input && a.role == b.role;
}

static inline bool
ace6_ufcs_pdo_ack_pending(const struct ace6_ufcs_pdo_transaction *pdo)
{
	return pdo->phase == UFCS_PDO_WAIT_VOLTAGE_ACK || pdo->phase == UFCS_PDO_WAIT_CURRENT_ACK;
}

bool ace6_adsp_pmic_start(bool subscribe_usb);
void ace6_adsp_pmic_stop(void);
int ace6_adsp_pmic_send(unsigned query);
/* For the battery worker's future charge policy. The caller supplies a
 * policy-derived value. ETIMEDOUT means the write may have taken effect. */
int ace6_adsp_pmic_set(enum ace6_pmic_control control, uint32_t value);
/* Bind a request to the inspected attachment and transport under the
 * GLINK lock. Consume the reply with the session used to send it. */
int ace6_adsp_pmic_send_in_session(unsigned query, const struct ace6_ufcs_session_id *session);
int ace6_adsp_pmic_set_in_session(enum ace6_pmic_control control, uint32_t value,
    const struct ace6_ufcs_session_id *session);
int ace6_adsp_pmic_ufcs_auth_send(const struct ace6_ufcs_provider_reply *provider, bool provision,
    const struct ace6_ufcs_session_id *session);
/* A NULL verdict consumes the provisioning acknowledgement. */
int ace6_adsp_pmic_ufcs_auth_result(enum ace6_ufcs_verdict *verdict, const struct ace6_ufcs_session_id *session);
/* Pass a result pointer for GET or NULL for a SET acknowledgement. */
int ace6_adsp_pmic_result(struct ace6_pmic_sample *sample);
int ace6_adsp_pmic_result_in_session(struct ace6_pmic_sample *sample, const struct ace6_ufcs_session_id *session);
bool ace6_adsp_pmic_take_usb_notice(bool *connected);
unsigned ace6_adsp_pmic_take_ufcs_notices(struct ace6_ufcs_session_id *session);
/* Read the current session's 0x70 latch without consuming it. */
bool ace6_adsp_pmic_ufcs_power_ready(const struct ace6_ufcs_session_id *session);
/* Only the battery worker owns the transaction. It must confirm buck input
 * suspend and, for loaded requests, physical pump ownership and protections.
 * Drain a pending ACK on cancellation. The acknowledged pair describes the
 * last complete SET pair; rail and pump state require independent reads. */
bool ace6_adsp_pmic_ufcs_begin_pdo(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    const struct ace6_ufcs_caps *caps, struct ace6_ufcs_request request);
/* Both SETs require live protection. ESTALE before voltage permits a replan
 * within the READY deadline. After voltage, expiry or an epoch change before
 * the current SET requires exit after draining the voltage ACK. Pass NULL
 * and UINT64_MAX for a pair independent of those measurements. */
int ace6_adsp_pmic_ufcs_poll_pdo(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    uint32_t protection_ma, uint64_t valid_through_ms, const struct ace6_ufcs_input_epoch *epoch);
/* EAGAIN identifies the read needed to confirm the input or sink role. */
int ace6_adsp_pmic_ufcs_input(const struct ace6_ufcs_session_id *session, bool sink, unsigned *query);
/* Snapshot the epochs only while this attachment is a qualified sink. */
int ace6_adsp_pmic_ufcs_input_epoch(const struct ace6_ufcs_session_id *session, struct ace6_ufcs_input_epoch *epoch);
void ace6_adsp_pmic_reconnect(void);

#endif
