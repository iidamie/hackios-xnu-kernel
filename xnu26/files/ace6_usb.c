/* SPDX-License-Identifier: MIT */
#include <stdbool.h>
#include "kconfig.h"

#if CONFIG_ACE6_USB_RUNTIME
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <pexpert/device_tree.h>
#include <pexpert/pexpert.h>
#include <sys/ace6_battery.h>
#include <sys/ace6_usb.h>

#include "ace6/probe_mmio.h"
#include "ace6/GpuStage26.h"
#include "board.h"
#include "log.h"
#include "ace6/usb_runtime_generated.inc"

extern void hakios_ace6_usb_request_return(void);

static struct {
	uint64_t physical;
	uint64_t bytes;
	vm_offset_t address;
} xu_maps[] = { ACE6_XUSB_MMIO_MAPS };

static LCK_GRP_DECLARE(xu_group, "ace6-xnu-usb");
static LCK_MTX_DECLARE(xu_lock, &xu_group);
static bool xu_stop_requested;
static bool xu_writes_enabled;
static bool xu_touched;
static bool xu_started;
static bool xu_cleaned;
static bool xu_dpdm_busy;
static unsigned xu_polls, xu_events, xu_errors;
static struct ace6_usb_gate xu_gate;
static struct ace6_usb_context xu_context;

static bool
xu_workspace_valid(void)
{
	DTEntry chosen;
	const void *value;
	unsigned int size;
	uint64_t staging[3];

	if (SecureDTLookupEntry(NULL, "/chosen", &chosen) != kSuccess ||
	    SecureDTGetProperty(chosen, "hakios,ace6-xnup-reservation", &value, &size) != kSuccess ||
	    size != sizeof(staging)) {
		return false;
	}
	memcpy(staging, value, sizeof(staging));
	return ace6_usb_workspace_valid(staging[0], staging[1], staging[2]);
}

static vm_offset_t
xu_address(UINTN physical)
{
	for (unsigned i = 0; i < sizeof(xu_maps) / sizeof(xu_maps[0]); i++) {
		uint64_t offset = physical - xu_maps[i].physical;
		if (xu_maps[i].address && offset <= xu_maps[i].bytes - sizeof(uint32_t)) {
			return xu_maps[i].address + offset;
		}
	}
	return 0;
}

static void
xu_fence(void)
{
	__asm__ volatile("dmb osh" ::: "memory");
}

static UINT32
xu_mmio_read(UINTN physical)
{
	vm_offset_t address = xu_address(physical);
	if (!address || (physical & 3)) {
		return UINT32_MAX;
	}
	return ace6_probe_load(address);
}

static void
xu_mmio_write(UINTN physical, UINT32 value)
{
	vm_offset_t address = xu_address(physical);
	bool allowed = (physical >= ACE6_USB_CORE + 0xc100 && physical < ACE6_USB_CORE + 0xc900) ||
	    physical == ACE6_USB_QSCRATCH + 8 || physical == ACE6_USB_QSCRATCH + 0x10;
	if (!xu_writes_enabled || !allowed || !address || (physical & 3)) {
		xu_errors++;
		return;
	}
	xu_touched = true;
	xu_fence();
	*(volatile UINT32 *)address = value;
	xu_fence();
}

static EFI_STATUS
xu_stall(UINTN us)
{
	if (us > 500000) {
		return EFI_INVALID_PARAMETER;
	}
	if (DirectExitText) {
        uint64_t deadline;
        clock_interval_to_deadline((uint32_t)us, NSEC_PER_USEC, &deadline);
        while (mach_absolute_time() < deadline) __builtin_arm_yield();
    } else {
        delay_for_interval((uint32_t)us, NSEC_PER_USEC);
    }
	return EFI_SUCCESS;
}

static void
xu_assert_fail(const char *message)
{
	panic("Ace 6 DWC3 invariant: %s", message);
}

static UINT64
xu_uptime_ms(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_MSEC;
}

static void
xu_log_line(const char *text)
{
	if (!DirectExitText) hakios_say("ace6-usb: %s", text);
}

static UINT32
xu_core_read(UINT32 reg)
{
	return xu_mmio_read(ACE6_USB_CORE + reg);
}

static void
xu_core_write(UINT32 reg, UINT32 value)
{
	xu_mmio_write(ACE6_USB_CORE + reg, value);
}

static usb_u32
xu_platform_read(usb_u64 physical)
{
	return xu_mmio_read(physical);
}

static void
xu_platform_write(usb_u64 physical, usb_u32 value)
{
	xu_mmio_write(physical, value);
}

static bool
xu_controller_quiet(void)
{
	uint32_t dctl = xu_core_read(DWC3_DCTL);
	uint32_t dsts = xu_core_read(DWC3_DSTS);

	return !(dctl & (DWC3_DCTL_RUN_STOP | ACE6_USB_RESET_SOFT)) &&
	    dsts != UINT32_MAX && (dsts & DWC3_DSTS_DEVCTRLHLT) &&
	    !xu_core_read(DWC3_DEVTEN) && !xu_core_read(DWC3_DALEPENA) &&
	    !xu_core_read(DWC3_GEVNTADRLO(0)) && !xu_core_read(DWC3_GEVNTADRHI(0)) &&
	    !(xu_core_read(DWC3_GEVNTSIZ(0)) & 0xffffu) &&
	    !(xu_core_read(DWC3_GEVNTCOUNT(0)) & 0xfffcu);
}

EFI_STATUS
UsbfnPlatformGetData(USBFN_PLATFORM_DATA *data)
{
	uint32_t code = ace6_usb_check(xu_platform_read, &xu_gate);
	bool identity = code == UsbGateSmmuTranslated &&
	    ace6_usb_context_check(xu_platform_read, &xu_gate, &xu_context) == UsbContextIdentity;
	bool quiet = (code == UsbGateReady || identity) && xu_controller_quiet();

	hakios_say("ace6-usb: gate=%s core=%08x sid=%08x bank=%u context=%s handoff=%u\n",
	    ace6_usb_gate_name(code), xu_gate.core_id, xu_gate.s2cr, xu_context.bank,
	    identity ? ace6_usb_context_name(xu_context.code) : "unverified", quiet);
	if (!quiet) {
		return EFI_NOT_READY;
	}

	ZeroMem(data, sizeof(*data));
	data->ControllerBase = ACE6_USB_CORE;
	data->MaximumSpeed = UsbBusSpeedHigh;
	data->UtmiWidth = (xu_gate.usb2_cfg & 8) ? UsbfnUtmiWidth16Bit : UsbfnUtmiWidth8Bit;
	data->Usb2FreeClockExists = (xu_gate.usb2_cfg & (1u << 30)) != 0;
	data->SuperSpeedPhyDisabled = TRUE;
	data->VendorId = 0x2a70;
	data->ProductId = 0xd00d;
	xu_writes_enabled = true;
	return EFI_SUCCESS;
}

static void
xu_wrapper_delay(UINT32 us)
{
	(void)xu_stall(us);
}

EFI_STATUS
UsbfnPlatformPhyInit(void)
{
	struct ace6_usb_wrapper wrapper;

	return xu_writes_enabled &&
	       ace6_usb_wrapper_prepare(xu_platform_read, xu_platform_write, xu_wrapper_delay, &wrapper) == UsbWrapperReady
	       ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

EFI_STATUS UsbfnPlatformPhyExit(void)
{
	return ace6_usb_wrapper_session(xu_platform_read, xu_platform_write, false) ?
	    EFI_SUCCESS : EFI_DEVICE_ERROR;
}
BOOLEAN UsbfnPlatformIsVbusPresent(void)
{
	uint32_t hs = xu_platform_read(ACE6_USB_QSCRATCH + 0x10);
	return hs != UINT32_MAX && (hs & ACE6_USB_QSCRATCH_VBUS_VALID) != 0;
}
VOID UsbfnPlatformDriverStatus(EFI_STATUS status) { xu_driver_status = status; }
VOID UsbfnPlatformEvent(UINT32 event) { (void)event; }

static bool
xu_force_halt(void)
{
	if (!xu_touched || xu_controller_quiet()) {
		return true;
	}
	uint32_t dctl = xu_core_read(DWC3_DCTL);
	if (dctl == UINT32_MAX) {
		return false;
	}
	xu_core_write(DWC3_DCTL, dctl & ~DWC3_DCTL_RUN_STOP);
	for (unsigned i = 0; i < 10000; i++) {
		uint32_t dsts = xu_core_read(DWC3_DSTS);
		if (dsts == UINT32_MAX) {
			return false;
		}
		if (dsts & DWC3_DSTS_DEVCTRLHLT) {
			xu_core_write(DWC3_DEVTEN, 0);
			xu_core_write(DWC3_DALEPENA, 0);
			xu_core_write(DWC3_GEVNTSIZ(0), 0x80000000u);
			xu_core_write(DWC3_GEVNTADRLO(0), 0);
			xu_core_write(DWC3_GEVNTADRHI(0), 0);
			uint32_t count = xu_core_read(DWC3_GEVNTCOUNT(0));
			if (count != UINT32_MAX && (count & 0xfffcu)) {
				xu_core_write(DWC3_GEVNTCOUNT(0), count & 0xfffcu);
			}
			__asm__ volatile("dsb sy" ::: "memory");
			return xu_controller_quiet();
		}
		xu_stall(1);
	}
	return false;
}

#include "Ace6UsbSession.inc"

bool
hakios_ace6_usb_dpdm_idle(void)
{
	return !__atomic_load_n(&xu_dpdm_busy, __ATOMIC_ACQUIRE);
}

static void
xu_cleanup(void)
{
	if (xu_cleaned) {
		return;
	}
	if (Usb && xu_static_device.Started && !xu_session_stop()) {
		xu_errors++;
		return;
	}
	if (!xu_force_halt()) {
		xu_errors++;
		return;
	}
	if (Usb) {
		void *buffers[] = { Rx, Tx, Ctrl, Blob };
		for (unsigned i = 0; i < sizeof(buffers) / sizeof(buffers[0]); i++) {
			if (buffers[i] && EFI_ERROR(Usb->FreeTransferBuffer(Usb, buffers[i]))) {
				xu_errors++;
			}
		}
		Ace6XnuDwc3FreeResources(&xu_static_device);
		Rx = Tx = Ctrl = Blob = NULL;
	}
	if (xu_dma_pool.virtual_base && !xu_dma_pool.live) {
		ace6_probe_unmap((vm_offset_t)xu_dma_pool.virtual_base, ACE6_XUSB_DMA_BYTES);
		xu_dma_pool.virtual_base = NULL;
	}
	for (unsigned i = 0; i < sizeof(xu_maps) / sizeof(xu_maps[0]); i++) {
		/* Keep the core mapped for the last check on the boot CPU. */
		if (xu_maps[i].address && (!xu_touched || xu_maps[i].physical != ACE6_USB_CORE + 0xc000)) {
			ace6_probe_unmap(xu_maps[i].address, xu_maps[i].bytes);
			xu_maps[i].address = 0;
		}
	}
	xu_cleaned = true;
}

static bool xu_poll(void);
#include "DirectUsbExit.inc"

void
hakios_ace6_usb_stop(void)
{
    lck_mtx_lock(&xu_lock);
    if (xu_started && !xu_cleaned && !direct_usb_resume()) {
        lck_mtx_unlock(&xu_lock);
        return;
    }
	xu_stop_requested = true;
	xu_cleanup();
	lck_mtx_unlock(&xu_lock);
}

/* Called with the other CPUs stopped and local interrupts masked. */
bool
hakios_ace6_usb_quiesce(void)
{
	if (!xu_touched) {
		return true;
	}
	bool quiet = xu_force_halt();
	hakios_say("ace6-usb: quiesced started=%u polls=%u events=%u rx=%llu tx=%llu quiet=%u pages=%u errors=%u\n",
	    xu_started, xu_polls, xu_events, (unsigned long long)RuntimeDataRxBytes,
	    (unsigned long long)RuntimeDataTxBytes, quiet, xu_dma_pool.live, xu_errors);
	return quiet;
}

static bool
xu_setup(void)
{
	for (unsigned i = 0; i < sizeof(xu_maps) / sizeof(xu_maps[0]); i++) {
		uint64_t physical = xu_maps[i].physical;
		uint64_t bytes = xu_maps[i].bytes;
		if (physical == ACE6_USB_CORE + 0xc000 || physical == (ACE6_USB_QSCRATCH & ~0xfffULL)) {
			xu_maps[i].address = ml_io_map_unmappable(physical, bytes, VM_WIMG_IO);
		} else {
			xu_maps[i].address = ace6_probe_map(physical, bytes);
		}
		if (!xu_maps[i].address) {
			hakios_say("ace6-usb: mapping failed at %llx\n", (unsigned long long)physical);
			return false;
		}
	}

	xu_dma_pool.virtual_base = (void *)ml_io_map_unmappable(ACE6_XUSB_DMA_BASE, ACE6_XUSB_DMA_BYTES, VM_WIMG_IO);
	if (!xu_dma_pool.virtual_base) {
		return false;
	}
	EFI_STATUS status = InitUsbfnAce6XnuDwc3Driver(NULL, NULL);
	if (EFI_ERROR(status) || EFI_ERROR(xu_driver_status) || !xu_protocol) {
		hakios_say("ace6-usb: init failed status=%llx driver=%llx\n",
		    (unsigned long long)status, (unsigned long long)xu_driver_status);
		return false;
	}
	Usb = xu_protocol;
	if (EFI_ERROR(Usb->AllocateTransferBuffer(Usb, CHUNK, (void **)&Rx)) ||
	    EFI_ERROR(Usb->AllocateTransferBuffer(Usb, CHUNK, (void **)&Tx)) ||
	    EFI_ERROR(Usb->AllocateTransferBuffer(Usb, 512, (void **)&Ctrl)) ||
	    EFI_ERROR(Usb->AllocateTransferBuffer(Usb, CHUNK, (void **)&Blob))) {
		hakios_say("ace6-usb: transfer buffer allocation failed\n");
		return false;
	}
	ace6_usb_crc_table(CrcTable);
	const struct ace6_battery_usb sample = ace6_battery_usb_snapshot();
	if (xu_port_role(sample) == XU_PORT_NO_DATA) {
		if (!xu_session_park()) return false;
	} else if (!xu_session_start()) return false;
	xu_started = true;
	hakios_say("ACE6 XNU USB SERVICE READY; serial=ACE6XNU01 dma=c2000000 bytes=400000 max=10000\n");
	return true;
}

static bool
xu_poll(void)
{
	xu_polls++;
	for (unsigned i = 0; i < 32; i++) {
		EFI_USBFN_MESSAGE message;
		EFI_USBFN_MESSAGE_PAYLOAD payload;
		UINTN size = sizeof(payload);
		if (EFI_ERROR(Usb->EventHandler(Usb, &message, &size, &payload))) {
			return false;
		}
		if (message == EfiUsbMsgNone) {
			break;
		}
		xu_events++;
		if (message == EfiUsbMsgSetupPacket) {
			Setup(&payload.udr);
		} else if (message == EfiUsbMsgBusEventSpeed) {
			Speed = payload.ubs;
		} else if (message == EfiUsbMsgBusEventReset || message == EfiUsbMsgBusEventDetach) {
			xu_reset_session();
		} else if (message == EfiUsbMsgEndpointStatusChangedRx && payload.utr.EndpointIndex == 1) {
			RxPending = FALSE;
			if (Configured && payload.utr.TransferStatus == UsbTransferStatusComplete) {
				if (payload.utr.Buffer != Rx || payload.utr.BytesTransferred > CHUNK) {
					return false;
				}
				ReceivedPacket(payload.utr.BytesTransferred);
			} else if (Configured) {
				Phase = Command;
				BlobValid = FALSE;
				ace6_ipa_receive_aborted();
				Reply("FAIL", "receive aborted");
			}
		} else if (message == EfiUsbMsgEndpointStatusChangedTx && payload.utr.EndpointIndex == 1) {
			const BOOLEAN stop_reply = TxPending && RuntimeStopReplyPending;
			RuntimeStopReplyPending = FALSE;
			TxPending = FALSE;
			if (payload.utr.TransferStatus != UsbTransferStatusComplete ||
			    payload.utr.BytesTransferred != TxBytes || payload.utr.Buffer != Tx) {
				xu_errors++;
				ace6_ipa_receive_aborted();
				Phase = Command;
				BlobValid = FALSE;
				Receive();
			} else if (stop_reply) {
				/* The reply completed. The loader's thread call owns teardown. */
				hakios_ace6_usb_request_return();
				Receive();
			} else if (Phase == Upload) {
				UploadNext();
			} else {
				Receive();
			}
		}
	}
	return true;
}

static void
xu_thread(__unused void *parameter, __unused wait_result_t result)
{
	lck_mtx_lock(&xu_lock);
	if (!xu_stop_requested && !xu_setup()) {
		xu_errors++;
		xu_stop_requested = true;
	}
	uint64_t next_supply_check = 0;
	while (!xu_stop_requested) {
		uint64_t now = xu_uptime_ms();
		if (now >= next_supply_check) {
			next_supply_check = now + 25;
			if (!xu_session_sync(ace6_battery_usb_snapshot())) {
				hakios_say("ace6-usb: device session transition failed\n");
				xu_errors++;
				xu_stop_requested = true;
				break;
			}
		}
		if (xu_static_device.Started && !xu_poll()) {
			xu_errors++;
			xu_stop_requested = true;
			break;
		}
		__atomic_store_n(&direct_usb_owner, USB_IDLE, __ATOMIC_RELEASE);
		lck_mtx_unlock(&xu_lock);
		assert_wait_timeout((event_t)&xu_stop_requested, THREAD_UNINT, 1, NSEC_PER_MSEC);
		thread_block(THREAD_CONTINUE_NULL);
        lck_mtx_lock(&xu_lock);
        if (!xu_stop_requested && !direct_usb_resume()) {
            lck_mtx_unlock(&xu_lock);
            thread_terminate(current_thread());
            return;
        }
    }
    xu_cleanup();
	lck_mtx_unlock(&xu_lock);
	thread_terminate(current_thread());
}

void
hakios_ace6_usb_init(void)
{
	uint32_t enabled = 0;
	thread_t thread;

	if (!hakios_board_has(HAKIOS_HAS_USB_DWC3_ACE6) ||
	    !PE_parse_boot_argn("ace6_usb", &enabled, sizeof(enabled)) || (enabled != 1 && enabled != 2)) {
		return;
	}
	if (!xu_workspace_valid()) {
		hakios_say("ace6-usb: missing or overlapping RAM DMA reservation\n");
		return;
	}
	os_atomic_store(&ipa_enabled, enabled == 2, release);
	__atomic_store_n(&xu_dpdm_busy, true, __ATOMIC_RELEASE);
	if (kernel_thread_start(xu_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		__atomic_store_n(&xu_dpdm_busy, false, __ATOMIC_RELEASE);
		hakios_say("ace6-usb: could not start worker\n");
	}
}
#else
void hakios_ace6_usb_init(void) {}
void hakios_ace6_usb_stop(void) {}
bool hakios_ace6_usb_quiesce(void) { return true; }
bool hakios_ace6_usb_dpdm_idle(void) { return true; }
#endif
