// SPDX-License-Identifier: MIT
#pragma once
// Each Vulkan program enumerates with a temporary connection, then opens its
// logical device. Every standard connection runs the same admission probe.
namespace Ace6StandardSession {
enum : unsigned {
 Programs=2,
 SessionsPerProgram=2,
 SessionGoal=Programs*SessionsPerProgram,
 AdmissionJobsPerSession=3,
 AdmissionJobs=SessionGoal*AdmissionJobsPerSession
};
}
