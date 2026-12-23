#ifndef _SYS_ANNIBALE_MODEM_OBSERVATION_H_
#define _SYS_ANNIBALE_MODEM_OBSERVATION_H_

#include <stdint.h>
#include <sys/ioccom.h>

#define ACE6_MODEM_OBSERVATION_UNKNOWN UINT8_MAX

enum ace6_modem_gw_observation {
	ACE6_MODEM_GW_UNKNOWN,
	ACE6_MODEM_GW_UNASSIGNED,
	ACE6_MODEM_GW_ASSIGNED,
};

enum ace6_modem_nas_observation_source {
	ACE6_MODEM_NAS_UNKNOWN,
	ACE6_MODEM_NAS_MATCHED_REPLY,
	ACE6_MODEM_NAS_INDICATION,
};

/* Cached observations from one boot. Ticks use mach_absolute_time().
 * target_confirmed requires unique primary GW, mapped USIM, and verified idle.
 * ready_interval is zero without a confirmed primary GW READY interval.
 * A NAS sample with ready_interval zero has no READY association.
 * pin1_state uses wire values 1 (unverified) through 5 (permanently blocked).
 * app_state and pin1_state are zero when unknown. Retries and registration
 * use ANNIBALE_MODEM_OBSERVATION_UNKNOWN, so observed zero remains meaningful.
 */
struct ace6_modem_observation {
	uint64_t mpss_session, ready_interval, uim_ticks, nas_ticks;
	uint8_t ap_state, primary_gw, app_state, pin1_state;
	uint8_t pin1_retries, nas_registration, nas_source, target_confirmed;
};

#define ACE6_MODEM_IOC_OBSERVATION _IOR('M', 9, struct ace6_modem_observation)

#endif /* _SYS_ANNIBALE_MODEM_OBSERVATION_H_ */
