// SPDX-License-Identifier: MIT
#pragma once
#include "StandardSessionContract.h"
enum : unsigned {
 Ace6LeasedBurstRounds=16,
 Ace6LeasedProcessJobs=2+2*Ace6LeasedBurstRounds+1,
 Ace6LeasedProcessBoCount=3,
 Ace6LeasedTurnoverJobs=2,
 Ace6LeasedExitRounds=4,
 Ace6LeasedExitJobs=2*Ace6LeasedExitRounds,
 Ace6LeasedFifoWaiterJobs=1,
 Ace6LeasedMixedCancelledSessions=3,
 Ace6LeasedMixedJobs=4+Ace6LeasedFifoWaiterJobs,
 Ace6LeasedProcessWordChecks=8192*Ace6LeasedProcessJobs,
 Ace6LeasedProcessLastFence=1+Ace6LeasedProcessJobs,
 Ace6LeasedDiagnosticJobs=Ace6StandardSession::AdmissionJobs,
 Ace6LeasedCompletionGoal=Ace6LeasedProcessJobs+Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs+Ace6LeasedDiagnosticJobs+Ace6LeasedMixedJobs,
 Ace6LeasedExpectedReferences=Ace6LeasedProcessJobs*Ace6LeasedProcessBoCount+
  2*(Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs+Ace6LeasedMixedJobs)
};
