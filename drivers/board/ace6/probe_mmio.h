/* SPDX-License-Identifier: MIT */
#pragma once

#include <arm/memory_types.h>
#include <mach/vm_param.h>
#include <mach/vm_prot.h>
#include <vm/memory_types.h>
#include "../kernel.h"

extern vm_offset_t io_map(vm_map_offset_t, vm_size_t, unsigned int, vm_prot_t, bool);

static inline vm_offset_t
ace6_probe_map(uint64_t physical, uint64_t bytes)
{
	return io_map(physical, bytes, VM_WIMG_IO, VM_PROT_READ, true);
}

static inline void
ace6_probe_unmap(vm_offset_t address, uint64_t bytes)
{
	vm_offset_t page = trunc_page(address);
	ml_io_unmap(page, round_page(address - page + bytes));
}

static inline uint32_t
ace6_probe_load(vm_offset_t address)
{
	__asm__ volatile("dsb sy" ::: "memory");
	uint32_t value = *(const volatile uint32_t *)address;
	__asm__ volatile("dsb sy" ::: "memory");
	return value;
}
