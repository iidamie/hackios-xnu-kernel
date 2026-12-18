// SPDX-License-Identifier: MIT
#pragma once
#include <sys/sysctl.h>
#include <unistd.h>
#include "FifoProbeDiagnosticWire.h"
static void ace6_fifo_note(unsigned stage,unsigned role,unsigned status,unsigned detail=0){
 Ace6FifoProbeDiagnostic note{stage,role,status,detail,unsigned(getpid())};
 (void)sysctlbyname("kern.hakios.ace6_fifo_probe",nullptr,nullptr,&note,sizeof note);
}
static void ace6_fifo_parent_failure(unsigned stage,unsigned role,unsigned status,unsigned detail=0){
 Ace6FifoProbeDiagnostic note{};size_t bytes=sizeof note;
 // Preserve a child's more specific error if it reached the diagnostic call.
 if(sysctlbyname("kern.hakios.ace6_fifo_probe",&note,&bytes,nullptr,0)||bytes!=sizeof note||!note.stage)
  ace6_fifo_note(stage,role,status,detail);
}
