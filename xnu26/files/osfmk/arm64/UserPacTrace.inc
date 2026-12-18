/* Included by sleh.c inside its arm64 pointer authentication support. */
extern int proc_pid(proc_t proc);

static void
ace6_trace_user_pac(arm_saved_state_t *state, uint64_t esr, uint32_t instr)
{
	static uint32_t failures;
	proc_t proc = current_proc();
	const char *name = proc_best_name(proc);
	if (!name) {
		name = "?";
	}
	if (__atomic_add_fetch(&failures, 1, __ATOMIC_RELAXED) > 32 &&
	    strcmp(name, "CoolMarket") && strcmp(name, "QQ") &&
	    strcmp(name, "QQWidgetExtension") && strcmp(name, "ScreenshotServicesService")) {
		return;
	}

	struct user64_dyld_all_image_infos infos = {};
	user64_addr_t main_image = 0;
	user_addr_t info_address = task_get_all_image_info_addr(current_task());
	int error = info_address ? copyin(info_address, &infos, sizeof(infos)) : EINVAL;
	if (error) {
		bzero(&infos, sizeof(infos));
	} else if (infos.infoArrayCount && infos.infoArray) {
		(void)copyin(infos.infoArray, &main_image, sizeof(main_image));
	}

	char line[320];
	snprintf(line, sizeof(line), "ace6-pac: %s[%d] pc=%#llx lr=%#llx esr=%#llx insn=%08x "
	    "dyld=%#llx main=%#llx cache=%#llx slide=%#llx infos=%#llx error=%d\n",
	    name, proc_pid(proc), (unsigned long long)get_saved_state_pc(state),
	    (unsigned long long)get_saved_state_lr(state), (unsigned long long)esr, instr,
	    (unsigned long long)infos.dyldImageLoadAddress, (unsigned long long)main_image,
	    (unsigned long long)infos.sharedCacheBaseAddress, (unsigned long long)infos.sharedCacheSlide,
	    (unsigned long long)info_address, error);
	loader_log_line(line);

	/* 23G90 libobjc class_data_bits_t::safe_ro authenticates its RO field here. */
	uint64_t pc = get_saved_state_pc(state);
	if (error || pc < infos.sharedCacheSlide ||
	    pc - infos.sharedCacheSlide != 0x1800aae08ULL || instr != 0xdac11a30) {
		return;
	}

	uint64_t field = get_saved_state_reg(state, 0);
	uint64_t stored;
	error = copyin(field, &stored, sizeof(stored));
	if (error) {
		return;
	}
	uint64_t address = stored;
	__asm__ volatile("xpacd %0" : "+r"(address));
	snprintf(line, sizeof(line), "ace6-pac: %s[%d] class_ro field=%#llx "
	    "target=%#llx signature_bits=%u\n", name, proc_pid(proc),
	    (unsigned long long)field, (unsigned long long)(address & ~7ULL),
	    address != stored ? 1u : 0u);
	loader_log_line(line);
}
