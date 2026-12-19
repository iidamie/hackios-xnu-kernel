/* Host replay of 23G90 partial SwapEnd updates on PLQ110. */
#include <cassert>
#include <cstdint>
#include <cstring>
#include "../../xnu26/files/iokit/Kernel/MiniFramebufferSwap.h"

struct MiniIOSurface {
	uint32_t sid;
	int holds;
};
static MiniIOSurface pool[512];

static MiniIOSurface *MiniIOSurfaceCopy(uint32_t sid)
{
	if (sid >= 512) return nullptr;
	pool[sid].sid = sid;
	pool[sid].holds++;
	return &pool[sid];
}

static void MiniIOSurfaceDrop(MiniIOSurface *surface)
{
	if (surface) {
		assert(surface->holds > 0);
		surface->holds--;
	}
}

static uint32_t swapWord(const uint8_t *swap, unsigned offset)
{
	uint32_t value;
	memcpy(&value, swap + offset, sizeof(value));
	return value;
}

#include "../../xnu26/files/iokit/Kernel/MiniFramebufferLayers.inc"

struct Frame {
	uint8_t bytes[SWAP_SIZE] = {};
	MiniIOSurface *queued[SWAP_LAYERS] = {};

	Frame(uint32_t set, uint32_t clear, uint32_t ui, uint32_t video)
	{
		memcpy(bytes + SWAP_LAYERS_SET, &set, 4);
		memcpy(bytes + SWAP_LAYERS_CLEARED, &clear, 4);
		memcpy(bytes + SWAP_SURFACE(1), &ui, 4);
		memcpy(bytes + SWAP_SURFACE(2), &video, 4);
		if (video) {
			int32_t src[] = {0, 0, 1272, 715};
			int32_t dst[] = {0, 354, 1272, 715};
			memcpy(bytes + SWAP_SOURCE(2), src, sizeof(src));
			memcpy(bytes + SWAP_DEST(2), dst, sizeof(dst));
			bytes[SWAP_ENABLED(2)] = 1;
		}
	}
	~Frame()
	{
		for (auto surface : queued) MiniIOSurfaceDrop(surface);
	}
};

int main()
{
	MiniFramebufferLayer layers[SWAP_LAYERS] = {};
	{
		Frame first(7, 1, 1, 437);
		assert(resolveSwapLayers(layers, first.bytes, first.queued));
		assert(pool[437].holds == 2);
	}
	assert(pool[437].holds == 1);
	{
		Frame ui(2, 0, 2, 0);
		assert(resolveSwapLayers(layers, ui.bytes, ui.queued));
		assert(swapWord(ui.bytes, SWAP_SURFACE(2)) == 437);
		assert(swapWord(ui.bytes, SWAP_SOURCE(2) + 8) == 1272);
		assert(swapWord(ui.bytes, SWAP_DEST(2) + 4) == 354);
		assert(swapWord(ui.bytes, SWAP_ENABLED(2)) == 1);
		assert(swapWord(ui.bytes, SWAP_LAYERS_SET) == 2);
		Frame bad(6, 0, 1, 999);
		assert(!resolveSwapLayers(layers, bad.bytes, bad.queued));
		assert(layers[1].surface == &pool[2] && pool[1].holds == 0);
		Frame next(4, 0, 0, 452);
		assert(resolveSwapLayers(layers, next.bytes, next.queued));
		assert(next.queued[1] == &pool[2] && next.queued[2] == &pool[452]);
		assert(ui.queued[2] == &pool[437] && pool[437].holds == 1);
	}
	assert(pool[437].holds == 0);
	{
		Frame clearVideo(6, 4, 1, 452);
		assert(resolveSwapLayers(layers, clearVideo.bytes, clearVideo.queued));
		assert(!clearVideo.queued[2] && !layers[2].surface);
		assert(swapWord(clearVideo.bytes, SWAP_DEST(2) + 4) == 0);
		Frame clearAll(0, 2, 0, 0);
		assert(resolveSwapLayers(layers, clearAll.bytes, clearAll.queued));
		Frame empty(0, 0, 0, 0);
		assert(resolveSwapLayers(layers, empty.bytes, empty.queued));
		for (auto surface : empty.queued) assert(!surface);
	}
	for (auto &surface : pool) assert(surface.holds == 0);
}
