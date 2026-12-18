/* Included by mach_msg.c. Observe the 23G90 display render and capture RPC. */
#include <kern/clock.h>

extern void proc_selfname(char *, int);
extern void loader_log_line(const char *);
bool ace6_screenshot_lookup_active(void);

static thread_t ace6_screenshot_render_thread;
static uint64_t ace6_screenshot_render_deadline;

bool
ace6_screenshot_lookup_active(void)
{
	uint64_t deadline = __atomic_load_n(&ace6_screenshot_render_deadline, __ATOMIC_ACQUIRE);
	return mach_absolute_time() < deadline &&
	       current_thread() == __atomic_load_n(&ace6_screenshot_render_thread, __ATOMIC_RELAXED);
}

/* After copyout the header contains 32-bit userspace port names. */
struct ace6_render_mig_reply {
	mach_msg_user_header_t header;
	NDR_record_t ndr;
	kern_return_t status;
};
_Static_assert(sizeof(struct ace6_render_mig_reply) == 36, "23G90 render reply prefix");

/* The first variable-length field in the 40220 userspace request is the display name. */
static void
ace6_trace_screenshot_display(mach_vm_address_t address, mach_msg_size_t size)
{
	enum {
		target_port_offset = 0x2c,
		auxiliary_port_offset = 0x38,
		name_count_offset = 0x50,
		name_offset = 0x54,
		render_mode_offset = 0xec,
		fixed_size = 244,
	};
	struct {
		mach_msg_user_header_t header;
		uint8_t fields[name_count_offset - sizeof(mach_msg_user_header_t)];
		uint32_t name_count;
	} request;
	_Static_assert(sizeof(request) == name_offset, "23G90 render request prefix");

	if (size < fixed_size || copyin(address, &request, sizeof(request)) != 0 ||
	    request.header.msgh_id != 40220 || request.header.msgh_size != size ||
	    !(request.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) || request.name_count > 256 ||
	    size != fixed_size + ((request.name_count + 3u) & ~3u)) {
		return;
	}

	char display[65] = { 0 };
	size_t length = MIN(request.name_count, sizeof(display) - 1);
	if (length && copyin(address + name_offset, display, length) != 0) {
		return;
	}
	for (size_t i = 0; i < length && display[i]; i++) {
		if ((unsigned char)display[i] < ' ' || (unsigned char)display[i] > '~') {
			display[i] = '?';
		}
	}
	uint32_t target, auxiliary;
	memcpy(&target, request.fields + target_port_offset - sizeof(request.header), sizeof(target));
	memcpy(&auxiliary, request.fields + auxiliary_port_offset - sizeof(request.header), sizeof(auxiliary));
	mach_msg_size_t padded_name = (request.name_count + 3u) & ~3u;
	struct {
		uint32_t mode;
		uint32_t options;
	} render;
	_Static_assert(render_mode_offset + sizeof(render) == fixed_size, "23G90 render request suffix");
	if (copyin(address + render_mode_offset + padded_name, &render, sizeof(render)) != 0) {
		return;
	}
	char line[208];
	snprintf(line, sizeof(line), "ace6-screenshot: render display name=\"%s\" mode=%u options=%#x target=%d auxiliary=%d\n",
	    display, render.mode, render.options, MACH_PORT_VALID(target), MACH_PORT_VALID(auxiliary));
	loader_log_line(line);
}

static void
ace6_trace_screenshot_ipc(mach_msg_id_t id, const mach_msg_recv_bufs_t *bufs,
    mach_msg_size_t size, mach_msg_return_t result)
{
	bool reply = id == 40320 || id == 40322 || id == 40326 || id == 40327;
	if (!reply && id != 40220 && id != 40222 && id != 40226 && id != 40227) {
		return;
	}
	char process[32];
	proc_selfname(process, sizeof(process));
	if (strcmp(process, reply ? "SpringBoard" : "backboardd")) {
		return;
	}
	static unsigned logged;
	if (__atomic_add_fetch(&logged, 1, __ATOMIC_RELAXED) > 24) {
		return;
	}
	if (!reply && id == 40220 && result == MACH_MSG_SUCCESS) {
		uint64_t deadline;
		clock_interval_to_deadline(1, NSEC_PER_SEC, &deadline);
		__atomic_store_n(&ace6_screenshot_render_thread, current_thread(), __ATOMIC_RELAXED);
		__atomic_store_n(&ace6_screenshot_render_deadline, deadline, __ATOMIC_RELEASE);
		ace6_trace_screenshot_display(bufs->recv_msg_addr, size);
	}
	int status = 0;
	bool has_status = false;
	if (reply && result == MACH_MSG_SUCCESS && size >= sizeof(struct ace6_render_mig_reply)) {
		struct ace6_render_mig_reply message;
		if (copyin(bufs->recv_msg_addr, &message, sizeof(message)) == 0 &&
		    message.header.msgh_id == id && !(message.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
		    message.header.msgh_size == size) {
			has_status = true;
			status = message.status;
		}
	}
	char line[160];
	snprintf(line, sizeof(line), "ace6-screenshot: %s render RPC %d receive=%#x bytes=%u status_present=%d status=%d\n",
	    process, id, result, size, has_status, status);
	loader_log_line(line);
}
