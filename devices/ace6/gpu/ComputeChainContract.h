// SPDX-License-Identifier: MIT
#pragma once
#include "LeasedWorkloadContract.h"
#ifndef ACE6_COMPUTE_CHAIN_JOBS
#define ACE6_COMPUTE_CHAIN_JOBS 2
#endif
// One enumeration connection and one logical-device connection per program.
// The compute probe runs first, then execs the system Metal display probe.
namespace Ace6ComputeChain {
enum : unsigned {
 StandardSessionGoal=Ace6StandardSession::SessionGoal,
 MixedRounds=4,
 InitialFence=1,
 LeasedPrefixJobs=Ace6LeasedProcessJobs+Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs,
 ComputeJobs=ACE6_COMPUTE_CHAIN_JOBS,
 ComputeFence=InitialFence+LeasedPrefixJobs+
  Ace6StandardSession::SessionsPerProgram*Ace6StandardSession::AdmissionJobsPerSession+ComputeJobs,
 MetalInitFence=ComputeFence+
  (StandardSessionGoal-Ace6StandardSession::SessionsPerProgram)*
   Ace6StandardSession::AdmissionJobsPerSession+1,
 FirstOwnerFence=MetalInitFence+1,
 FinalFence=FirstOwnerFence+3*MixedRounds
};
constexpr bool sessionsClosed(unsigned opens,unsigned closes,unsigned active){
 return opens>=StandardSessionGoal&&closes>=StandardSessionGoal&&!active;
}
// Both Metal connections run admission jobs after the compute dispatch.
constexpr unsigned ownerFence(unsigned round){return FirstOwnerFence+3*round+(round?1:0);}
constexpr unsigned waiterFence(unsigned round){return round?0:FirstOwnerFence+1;}
constexpr unsigned drawFence(unsigned round){return FirstOwnerFence+2+3*round;}
}
