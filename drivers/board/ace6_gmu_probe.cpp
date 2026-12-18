/* SPDX-License-Identifier: MIT */
extern "C" void loader_log_line(const char *line);
#include "log.h"
#include "ace6/GmuBoot26.h"
#include "ace6_gmu_probe_generated.inc"

extern "C" void hakios_ace6_gmu_probe(void);

#if ACE6_GMU_PROBE_HAS_FIRMWARE
static_assert(sizeof(ace6_gmu_firmware) == ACE6_GPU_FW_GMU_BYTES);
static A830GmuBlocks blocks;
static Ace6GmuImage gmu_image;

static int
prepare_image(void)
{
	if (gmu_image.image) {
		return 0;
	}
	static const uint8_t expected[] = ACE6_GPU_FW_GMU_SHA256;
	uint8_t digest[sizeof(expected)];

	NativeAdrenoSha256::hash(ace6_gmu_firmware, sizeof(ace6_gmu_firmware), digest);
	if (memcmp(digest, expected, sizeof(expected)) != 0) {
		hakios_say("ACE6 GPU GMU FIRMWARE BLOCKED; reason=sha256\n");
		return -1;
	}
	IOReturn result = A830GmuFirmware::parse(ace6_gmu_firmware, sizeof(ace6_gmu_firmware), &blocks);
	if (result != kIOReturnSuccess || blocks.end != sizeof(ace6_gmu_firmware)) {
		hakios_say("ACE6 GPU GMU FIRMWARE BLOCKED; reason=parse status=%x end=%u\n",
		    static_cast<unsigned>(result), blocks.end);
		return -1;
	}
	NativeAdrenoGmuPlan plan;
	if (NativeAdrenoGmuPlanRequests(blocks.request, blocks.requests, 65536, &plan) ||
	    blocks.count > Ace6GmuMaxBlocks || plan.count > Ace6GmuMaxRegions) {
		hakios_say("ACE6 GPU GMU FIRMWARE BLOCKED; reason=layout\n");
		return -1;
	}
	gmu_image.image = ace6_gmu_firmware;
	gmu_image.bytes = sizeof(ace6_gmu_firmware);
	gmu_image.count = blocks.count;
	gmu_image.metadata = blocks.metadata;
	gmu_image.data = blocks.data;
	gmu_image.regions = plan.count;
	gmu_image.table_bytes = static_cast<uint32_t>(plan.table_bytes);
	gmu_image.core = blocks.core;
	gmu_image.pwr = blocks.pwr;
	gmu_image.hfi = blocks.hfi;
	uint32_t offset = 0;
	for (unsigned i = 0; i < plan.count; i++) {
		const auto &region = plan.region[i];
		gmu_image.region[i] = {region.iova, region.bytes, offset, region.permissions, region.kind};
		offset += region.bytes;
	}
	gmu_image.data_bytes = (offset + 16383u) & ~16383u;
	for (unsigned i = 0; i < blocks.count; i++) {
		const auto &block = blocks.block[i];
		gmu_image.block[i] = {block.addr, block.size, block.offset, block.target};
	}
	if (!Ace6GmuImageValid(&gmu_image)) {
		gmu_image = {};
		hakios_say("ACE6 GPU GMU FIRMWARE BLOCKED; reason=staging-layout\n");
		return -1;
	}
	return 0;
}
#endif

int
hakios_ace6_gpu_gmu_image(const Ace6GmuImage **out)
{
	*out = nullptr;
#if ACE6_GMU_PROBE_HAS_FIRMWARE
	if (!prepare_image()) {
		*out = &gmu_image;
		return 0;
	}
#endif
	return -1;
}

void
hakios_ace6_gmu_probe(void)
{
#if ACE6_GMU_PROBE_HAS_FIRMWARE
	if (prepare_image()) {
		return;
	}
	for (unsigned i = blocks.metadata; i < blocks.count; ++i) {
		const A830GmuBlock &block = blocks.block[i];
		hakios_say("ace6-gmu-probe: addr=%08x bytes=%u target=%u\n",
		    block.addr, block.size, block.target);
	}
	hakios_say("ace6-gmu-probe: versions=%x core=%08x power=%08x hfi=%08x\n",
	    blocks.versions, blocks.core, blocks.pwr, blocks.hfi);
	hakios_say("ACE6 GPU GMU FIRMWARE PASS; bytes=%zu sha256=match metadata=%u data=%u requests=%u\n",
	    sizeof(ace6_gmu_firmware), blocks.metadata, blocks.data, blocks.requests);
#else
	hakios_say("ACE6 GPU GMU FIRMWARE BLOCKED; reason=no-local-firmware\n");
#endif
}

#include "ace6/GmuBoot26.inc"
