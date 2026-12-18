/* SPDX-License-Identifier: MIT */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <sys/annibale_scm.h>
#include "Sm8750Scm.inc"

static LCK_GRP_DECLARE(scm_group, "annibale-scm");
static LCK_MTX_DECLARE(scm_lock, &scm_group);
extern processor_t current_processor(void);
extern processor_t thread_bind(processor_t);

static uint64_t scm_now(__unused void *cookie)
{
 uint64_t ns;
 absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
 return ns / NSEC_PER_USEC;
}

static void scm_sleep(void *cookie, uint32_t us)
{
 assert_wait_timeout((event_t)cookie, THREAD_UNINT, us, NSEC_PER_USEC);
 thread_block(THREAD_CONTINUE_NULL);
}

static void scm_take(__unused void *cookie) { lck_mtx_lock(&scm_lock); }
static void scm_drop(__unused void *cookie) { lck_mtx_unlock(&scm_lock); }

static int scm_instruction(__unused void *cookie, uint64_t regs[8])
{
 __builtin_arm_dsb(0xf);
 int status = Sm8750ScmSmcInstruction(NULL, regs);
 __builtin_arm_dsb(0xf);
 return status;
}

static Sm8750Scm scm;
static const Sm8750ScmOps scm_ops = {
 &scm, scm_instruction, scm_now, scm_sleep, scm_take, scm_drop, NULL, NULL,
};
static Sm8750Scm scm = { .ops = &scm_ops, .budget_us = 500000u };

int32_t
annibale_scm_call(uint32_t function, uint32_t arginfo, const uint64_t args[4], Sm8750SmcResult *reply)
{
 Sm8750SmcResult local;
 if (!reply) reply = &local;
 /* Keep the A6 continuation on the CPU that issued the standard call. */
 processor_t previous = thread_bind(current_processor());
 thread_block(THREAD_CONTINUE_NULL);
 Sm8750ScmStatus status = (arginfo & 0xfu) > 4 ?
     Sm8750ScmCallExtended(&scm, function, arginfo, args, reply) :
     Sm8750ScmCall(&scm, function, arginfo, args, reply);
 thread_bind(previous);
 switch (status) {
 case Sm8750ScmOk:
  return 0;
 case Sm8750ScmError:
 case Sm8750ScmBusy:
  return (int32_t)reply->x0 ? (int32_t)reply->x0 : ANNIBALE_SCM_UNAVAILABLE;
 default:
  return reply->unfinished ? ANNIBALE_SCM_UNFINISHED : ANNIBALE_SCM_UNAVAILABLE;
 }
}
