/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADSP_PMIC_H
#define ACE6_ADSP_PMIC_H

#include "Ace6PmicControl.h"
#include "Ace6UfcsWire.h"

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
/* EAGAIN identifies the read needed to confirm the input or sink role. */
int ace6_adsp_pmic_ufcs_input(const struct ace6_ufcs_session_id *session, bool sink, unsigned *query);
void ace6_adsp_pmic_reconnect(void);

#endif
