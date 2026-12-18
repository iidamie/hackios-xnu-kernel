/* SPDX-License-Identifier: MIT */
#include <pexpert/pexpert.h>

#include "ace6/UsbGate.h"
#include "ace6/probe_mmio.h"
#include "board.h"
#include "log.h"

/* Register pages shared with the legacy Ace 6 USB map plan. */
#define USB_REGISTER_PAGE_SIZE 0x1000
static struct {
	uint64_t physical;
	vm_offset_t address;
} usb_pages[] = {
	{ 0x139000, 0 },                     /* USB GCC branches and GDSC */
	{ 0x150000, 0 },                     /* PHY reset */
	{ ACE6_USB_PHY, 0 },
	{ ACE6_USB_CORE + 0xc000, 0 },
	{ ACE6_USB_SMMU, 0 },               /* Global registers, SID 0x40 */
};

static uint32_t
usb_read(uint64_t physical)
{
	if ((physical & 3) == 0) {
		for (unsigned i = 0; i < sizeof(usb_pages) / sizeof(usb_pages[0]); i++) {
			uint64_t offset = physical - usb_pages[i].physical;
			if (offset <= USB_REGISTER_PAGE_SIZE - sizeof(uint32_t) && usb_pages[i].address) {
				return ace6_probe_load(usb_pages[i].address + offset);
			}
		}
	}
	return UINT32_MAX;
}

static void
usb_report_handoff(void)
{
	/* Match HandoffBoot() in Ace6RamBoot.inc. Read high-bit status as valid
	 * only if DSTS is accessible. */
	uint32_t dctl = usb_read(ACE6_USB_CORE + 0xc704);
	uint32_t dsts = usb_read(ACE6_USB_CORE + 0xc70c);
	uint32_t event_size = usb_read(ACE6_USB_CORE + 0xc408);
	uint32_t event_addr_lo = usb_read(ACE6_USB_CORE + 0xc400);
	uint32_t event_addr_hi = usb_read(ACE6_USB_CORE + 0xc404);
	uint32_t event_count = usb_read(ACE6_USB_CORE + 0xc40c);
	uint32_t de_vten = usb_read(ACE6_USB_CORE + 0xc708);
	uint32_t dalepena = usb_read(ACE6_USB_CORE + 0xc720);
	bool stopped = !(dctl & 0x80000000u) && dsts != UINT32_MAX && (dsts & 0x400000u) &&
	    !de_vten && !dalepena && !event_addr_lo && !event_addr_hi &&
	    !(event_size & 0xffffu) && !(event_count & 0xfffcu) &&
	    event_size != UINT32_MAX && event_count != UINT32_MAX;

	hakios_say("ACE6 XNU USB HANDOFF %s; DCTL=%08x DSTS=%08x DALEPENA=%08x DEVTEN=%08x event=%08x:%08x/%08x/%08x\n",
	    stopped ? "QUIESCENT" : "UNVERIFIED", dctl, dsts, dalepena, de_vten,
	    event_addr_hi, event_addr_lo, event_size, event_count);
}

void
hakios_ace6_usb_probe_init(void)
{
	uint32_t enabled = 0;

	if (!hakios_board_has(HAKIOS_HAS_USB_DWC3_ACE6) ||
	    !PE_parse_boot_argn("ace6_usb_probe", &enabled, sizeof(enabled)) || enabled != 1) {
		return;
	}

	hakios_say("ace6-usb-probe: reading inherited GCC, PHY, DWC3 and SMMU state\n");
	for (unsigned i = 0; i < sizeof(usb_pages) / sizeof(usb_pages[0]); i++) {
		usb_pages[i].address = ace6_probe_map(usb_pages[i].physical, USB_REGISTER_PAGE_SIZE);
	}

	struct ace6_usb_gate gate = {0};
	ace6_usb_check(usb_read, &gate);
	hakios_say("ACE6 XNU USB PROBE gate=%s phase=%u core=%08x usb2=%08x\n",
	    ace6_usb_gate_name(gate.code), gate.phase, gate.core_id, gate.usb2_cfg);
	hakios_say("ace6-usb-probe: clocks=%08x/%08x/%08x/%08x/%08x gdsc=%08x reset=%08x phy-reset=%08x phy=%08x/%08x/%08x\n",
	    gate.clocks[0], gate.clocks[1], gate.clocks[2], gate.clocks[3], gate.clocks[4],
	    gate.gdsc, gate.reset, gate.phy_reset, gate.phy_common, gate.phy_utmi, gate.phy_ctrl2);
	if (gate.phase >= 5) {
		hakios_say("ace6-usb-probe: smmu id0=%08x cr0=%08x scanned=%u valid=%u sid=0x40 matches=%u index=%u smr=%08x s2cr=%08x\n",
		    gate.smmu_id0, gate.smmu_cr0, gate.scanned, gate.valid, gate.matches, gate.index, gate.smr, gate.s2cr);
		usb_report_handoff();
	}

	for (unsigned i = 0; i < sizeof(usb_pages) / sizeof(usb_pages[0]); i++) {
		if (usb_pages[i].address) {
			ace6_probe_unmap(usb_pages[i].address, USB_REGISTER_PAGE_SIZE);
			usb_pages[i].address = 0;
		}
	}
}
