// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Userspace admission only. A timeout does not acknowledge a GPU fence or
// release storage; the caller keeps the normal device-lost retirement policy.
class Ace6TurnipBusyBudget final {
 uint64_t previous_,deadline_;
 unsigned attempts_=0;
public:
 static constexpr uint64_t Nanoseconds=5000000000ULL;
 static constexpr unsigned MaxAttempts=8192;
 explicit Ace6TurnipBusyBudget(uint64_t now):previous_(now),
  deadline_(now>UINT64_MAX-Nanoseconds?UINT64_MAX:now+Nanoseconds){}
 bool attempt(uint64_t now){
  if(now<previous_||now>=deadline_||attempts_==MaxAttempts)return false;
  previous_=now;++attempts_;return true;
 }
 uint64_t deadline()const{return deadline_;}
};
