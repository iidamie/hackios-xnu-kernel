/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_EXECUTOR_H
#define ACE6_NATIVE_CLIENT_EXECUTOR_H
#include <stdint.h>
/* One persistent synchronous handoff to the already-owned diagnostic thread.
 * The publisher serializes producers. Uncertain delivery/timeouts retain the
 * channel, callback argument, session and task; there is no reset/force-free.
 * wait_changed may wake spuriously but must not outlive its absolute deadline.
 * The platform must use a monotonic microsecond clock and retain the worker
 * until it acknowledges exit. This does not create or migrate that worker. */
struct Ace6NativeClientExecutorOps {
 void *cookie;uint64_t (*now_us)(void *);int (*on_worker)(void *);
 int (*wake_worker)(void *);int (*wait_changed)(void *,uint64_t);
 void (*notify_done)(void *);
 // Optional worker-only preparation while the publisher's producer lock is
 // still held. Failure quarantines the accepted request before its action.
 int (*before_action)(void *)=nullptr;
};
class Ace6NativeClientExecutor final {
 enum {Idle=0,Preparing=1,Pending=2,Running=3,Done=4,Closed=5,Quarantined=6};
 uint32_t state_=Idle;void (*action_)(void *)=nullptr;void *argument_=nullptr;
 uint32_t failure_=0,failure_state_=0;
 Ace6NativeClientExecutorOps ops_{};bool configured_=false;
 int fail(unsigned reason){uint32_t zero=0;if(__atomic_compare_exchange_n(&failure_,&zero,reason,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))__atomic_store_n(&failure_state_,state(),__ATOMIC_RELEASE);__atomic_store_n(&state_,Quarantined,__ATOMIC_RELEASE);return -1;}
public:
 Ace6NativeClientExecutor()=default;
 Ace6NativeClientExecutor(const Ace6NativeClientExecutor&)=delete;
 Ace6NativeClientExecutor&operator=(const Ace6NativeClientExecutor&)=delete;
 int configure(const Ace6NativeClientExecutorOps &ops){
  if(configured_||state_!=Idle||!ops.now_us||!ops.on_worker||!ops.wake_worker||!ops.wait_changed||!ops.notify_done)return -1;
  ops_=ops;configured_=true;return 0;
 }
 uint32_t state()const{return __atomic_load_n(&state_,__ATOMIC_ACQUIRE);}
 uint32_t failure()const{return __atomic_load_n(&failure_,__ATOMIC_ACQUIRE);}
 uint32_t failureState()const{return __atomic_load_n(&failure_state_,__ATOMIC_ACQUIRE);}
 bool canReturn()const{return state()==Closed;}
 bool seal(){uint32_t idle=Idle;return __atomic_compare_exchange_n(&state_,&idle,Closed,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||idle==Closed;}
 int run(void (*action)(void *),void *argument,uint64_t timeout_us){
  if(!configured_||!action||!argument||!timeout_us||timeout_us>2000000||ops_.on_worker(ops_.cookie))return -1;
  const uint64_t now=ops_.now_us(ops_.cookie);if(now>UINT64_MAX-timeout_us)return -1;const uint64_t deadline=now+timeout_us;
  uint32_t idle=Idle;if(!__atomic_compare_exchange_n(&state_,&idle,Preparing,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
  action_=action;argument_=argument;__atomic_store_n(&state_,Pending,__ATOMIC_RELEASE);
  if(ops_.wake_worker(ops_.cookie))return fail(1);
  for(;;){
   const uint32_t observed=state();
   if(observed==Done){action_=nullptr;argument_=nullptr;__atomic_store_n(&state_,Idle,__ATOMIC_RELEASE);return 0;}
   if(observed==Quarantined)return -1;
   if(ops_.now_us(ops_.cookie)>=deadline)return fail(2);
   const int waited=ops_.wait_changed(ops_.cookie,deadline);
   // Completion can precede wait registration: check it even after timeout.
   if(waited&&state()!=Done)return fail(3);
  }
 }
 int poll(){
  if(!configured_||!ops_.on_worker(ops_.cookie))return -1;
  uint32_t pending=Pending;
  if(!__atomic_compare_exchange_n(&state_,&pending,Running,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return pending==Quarantined?-1:1;
  if(!action_||!argument_)return fail(4);
  if(ops_.before_action&&ops_.before_action(ops_.cookie)){
   fail(5);ops_.notify_done(ops_.cookie);return -1;
  }
  action_(argument_);
  uint32_t running=Running;const bool complete=__atomic_compare_exchange_n(&state_,&running,Done,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
  ops_.notify_done(ops_.cookie);return complete?0:-1;
 }
};
#endif
