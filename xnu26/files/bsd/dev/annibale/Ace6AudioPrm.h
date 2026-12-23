/* AudioReach PRM commands and replies, including the PLQ110 LPASS sleep vote. */
#ifndef ACE6_AUDIO_PRM_H
#define ACE6_AUDIO_PRM_H

#include <stdbool.h>
#include <stdint.h>

#define ACE6_GPR_BASIC_RESULT       0x02001005u
#define ACE6_PRM_REQUEST_HW_RSC     0x0100100fu
#define ACE6_PRM_RELEASE_HW_RSC     0x01001010u
#define ACE6_PRM_REQUEST_HW_RSP     0x02001002u
#define ACE6_PRM_RELEASE_HW_RSP     0x02001003u
#define ACE6_PRM_HW_CLOCK           0x0800102cu
#define ACE6_PRM_HW_CORE            0x08001032u
#define ACE6_PRM_LPASS_AWAKE        0x08001a6eu

struct ace6_prm_resource {
	uint32_t parameter, id, rate;
};

/* A core or awake vote carries one ID. Clock votes carry a counted list,
 * with the frequency, attribute and root present only on acquisition. */
static inline unsigned
ace6_prm_resource_words(const struct ace6_prm_resource *resource, bool acquire, uint32_t words[5])
{
	if (resource->parameter != ACE6_PRM_HW_CLOCK) {
		words[0] = resource->id;
		return 1;
	}
	words[0] = 1;
	words[1] = resource->id;
	if (!acquire) return 2;
	words[2] = resource->rate;
	words[3] = 1; /* uncoupled internal clock */
	words[4] = 0; /* default root */
	return 5;
}

static inline uint32_t
ace6_prm_expected_reply(uint32_t request)
{
	switch (request) {
	case ACE6_PRM_REQUEST_HW_RSC: return ACE6_PRM_REQUEST_HW_RSP;
	case ACE6_PRM_RELEASE_HW_RSC: return ACE6_PRM_RELEASE_HW_RSP;
	default: return 0;
	}
}

static inline bool
ace6_prm_reply_completes(uint32_t request, uint32_t reply, const uint32_t words[2], uint32_t word_count)
{
	/* A successful basic reply is not the result of the PRM transaction. */
	return reply == ace6_prm_expected_reply(request) || (reply == ACE6_GPR_BASIC_RESULT &&
	    word_count >= 2 && words[0] == request && words[1] != 0);
}

static inline bool
ace6_prm_reply_succeeded(uint32_t request, uint32_t reply, const uint32_t words[2], uint32_t word_count)
{
	return reply == ace6_prm_expected_reply(request) && word_count >= 2 && words[1] == 0;
}

#endif
