/* SPDX-License-Identifier: MIT */
#ifndef _SYS_ANNIBALE_SCM_H_
#define _SYS_ANNIBALE_SCM_H_
#include "Sm8750Scm.h"

/* Positive: an issued call still owns resources. Negative: no call was started. */
enum { ACE6_SCM_UNFINISHED = 1, ACE6_SCM_UNAVAILABLE = -1000 };
int32_t ace6_scm_call(uint32_t function, uint32_t arginfo, const uint64_t args[4], Sm8750SmcResult *reply);
#endif
