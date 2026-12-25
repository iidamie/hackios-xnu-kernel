#ifndef _SYS_ANNIBALE_MODEM_PIN_H_
#define _SYS_ANNIBALE_MODEM_PIN_H_

#include <stdint.h>
#include <sys/ioccom.h>

enum ace6_modem_pin_state {
	ACE6_MODEM_PIN_UNAVAILABLE,
	ACE6_MODEM_PIN_ELIGIBLE,
	ACE6_MODEM_PIN_PENDING,
	ACE6_MODEM_PIN_ACCEPTED,
	ACE6_MODEM_PIN_REJECTED,
	ACE6_MODEM_PIN_UNKNOWN,
};

struct ace6_modem_pin_status {
	uint64_t observation;
	uint8_t retries, state, reserved[6];
};

struct ace6_modem_verify_pin {
	uint64_t observation;
	uint8_t length, pin[8], reserved[7];
};

#define ACE6_MODEM_IOC_PIN_STATUS _IOR('M', 6, struct ace6_modem_pin_status)
#define ACE6_MODEM_IOC_VERIFY_PIN _IOW('M', 7, struct ace6_modem_verify_pin)

#endif /* _SYS_ANNIBALE_MODEM_PIN_H_ */
