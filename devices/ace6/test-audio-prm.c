/* Host regression for request/release replies on the shared AudioReach transport. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../xnu26/files/bsd/dev/annibale/audio/Ace6AudioPrm.h"

int
main(void)
{
	const struct ace6_prm_resource awake = { .parameter = ACE6_PRM_LPASS_AWAKE, .id = 1 };
	const struct ace6_prm_resource core = { .parameter = ACE6_PRM_HW_CORE, .id = 2 };
	const struct ace6_prm_resource tx = { .parameter = ACE6_PRM_HW_CLOCK, .id = 0x30c, .rate = 19200000 };
	const uint32_t tx_acquire[] = { 1, 0x30c, 19200000, 1, 0 };
	uint32_t payload[5];
	assert(awake.parameter == 0x08001a6e && core.parameter == 0x08001032);
	assert(ace6_prm_resource_words(&awake, true, payload) == 1 && payload[0] == 1);
	assert(ace6_prm_resource_words(&awake, false, payload) == 1 && payload[0] == 1);
	assert(ace6_prm_resource_words(&core, true, payload) == 1 && payload[0] == 2);
	assert(ace6_prm_resource_words(&tx, true, payload) == 5);
	assert(memcmp(payload, tx_acquire, sizeof(tx_acquire)) == 0);
	assert(ace6_prm_resource_words(&tx, false, payload) == 2 && payload[0] == 1 && payload[1] == 0x30c);

	const uint32_t requests[] = { ACE6_PRM_REQUEST_HW_RSC, ACE6_PRM_RELEASE_HW_RSC };
	const uint32_t replies[] = { ACE6_PRM_REQUEST_HW_RSP, ACE6_PRM_RELEASE_HW_RSP };
	for (unsigned i = 0; i < 2; ++i) {
		uint32_t request = requests[i], reply = replies[i];
		uint32_t success[] = { request, 0 }, failure[] = { request, 4 };
		assert(ace6_prm_expected_reply(request) == reply);
		assert(!ace6_prm_reply_completes(request, ACE6_GPR_BASIC_RESULT, success, 2));
		assert(ace6_prm_reply_completes(request, ACE6_GPR_BASIC_RESULT, failure, 2));
		assert(!ace6_prm_reply_succeeded(request, ACE6_GPR_BASIC_RESULT, failure, 2));
		assert(!ace6_prm_reply_completes(request, replies[1u - i], success, 2));
		assert(ace6_prm_reply_completes(request, reply, success, 2));
		assert(ace6_prm_reply_succeeded(request, reply, success, 2));
		assert(!ace6_prm_reply_succeeded(request, reply, failure, 2));
		assert(!ace6_prm_reply_succeeded(request, reply, success, 1));
	}
	assert(ace6_prm_expected_reply(0x01001000u) == 0);
	puts("AudioReach PRM request and release tests passed");
	return 0;
}
