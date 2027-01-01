/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_PROVIDER_H
#define ACE6_UFCS_PROVIDER_H

#include <stdint.h>

/* Only the battery worker creates requests. Only the dedicated local
 * provider may submit a response. This ABI has no verdict or hardware calls. */
#define ACE6_UFCS_PROVIDER_PATH "/dev/hakios-ufcs-provider"
#define ACE6_UFCS_PROVIDER_IOCTL 0x80105501UL /* Darwin _IOW('U', 1, struct ace6_ufcs_provider_reply) */
#define ACE6_UFCS_GUEST_IOCTL 0x40016601UL

struct ace6_ufcs_provider_command {
	uint8_t bytes[136];
};

struct ace6_ufcs_provider_reply {
	uint8_t bytes[16];
};

#endif
