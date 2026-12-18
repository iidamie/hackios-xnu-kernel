// SPDX-License-Identifier: MIT
#pragma once
// Board diagnostic open type. Method records remain NativeAdreno ABI v2.
// Each opted-in connection has a kernel-owned automatic queue and snapshot.
#define ACE6_LEASED_CLIENT_TYPE 0x4c534532u
// Opt-in completion service on an authenticated leased GPU connection.
// Status only reads the software timeline; it never acknowledges GPU DMA.
enum : unsigned { Ace6LeasedCompletionEnable=0x7300, Ace6LeasedCompletionQuery=0x7301, Ace6LeasedCompletionWait=0x7302 };
// Empty authenticated request. Opts native Submit into bounded caller-side
// admission sleep (100 ms), retaining the shared ring's existing FIFO.
enum : unsigned { Ace6LeasedSubmitAdmissionEnable=0x7303 };
// Explicit opt-in for a longer FIFO admission budget. The legacy empty
// Enable retains 100 ms. Configure accepts 1..2,000,000,000 ns, only while
// this authenticated connection has no pending admission or outstanding job.
enum : unsigned { Ace6LeasedSubmitAdmissionConfigure=0x7304 };
struct Ace6LeasedSubmitAdmissionConfig { unsigned long long timeout_ns; };
static_assert(sizeof(Ace6LeasedSubmitAdmissionConfig)==8,"admission budget wire size");
// Waits for this connection's latest submitted fence. Timeout is bounded to
// 100 ms; zero is a passive nonblocking check. No GPU acknowledgement here.
struct Ace6LeasedCompletionWaitRequest { unsigned long long fence,timeout_ns; };
static_assert(sizeof(Ace6LeasedCompletionWaitRequest)==16,"completion wait wire size");
struct Ace6LeasedCompletionStatus {
 unsigned long long submitted,completed,autonomous_retirements;
 unsigned outstanding,enabled;
};
static_assert(sizeof(Ace6LeasedCompletionStatus)==32,"completion wire size");
