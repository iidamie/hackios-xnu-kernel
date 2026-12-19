/* SwapEnd updates only the layers named by its masks, as in HakiOS common's
 * MiniIOMobileFramebuffer::present. Keep the client state and each queued
 * frame independently referenced so a recycled surface ID cannot change either.
 * Called under fSwapLock with a private copy of the incoming request. */
struct MiniFramebufferLayer {
	MiniIOSurface *surface;
	uint32_t enabled;
	int32_t source[4];
	int32_t destination[4];
};

static bool
resolveSwapLayers(MiniFramebufferLayer *layers, uint8_t *swap, MiniIOSurface **queued)
{
	uint32_t set = swapWord(swap, SWAP_LAYERS_SET);
	uint32_t cleared = swapWord(swap, SWAP_LAYERS_CLEARED);
	/* Acquire the whole frame before changing the client's layer state. */
	for (unsigned i = 0; i < SWAP_LAYERS; i++) {
		uint32_t bit = 1u << i;
		uint32_t sid = layers[i].surface ? layers[i].surface->sid : 0;
		if (cleared & bit) {
			sid = 0;
		} else if (set & bit) {
			sid = swapWord(swap, SWAP_SURFACE(i));
		}
		queued[i] = sid ? MiniIOSurfaceCopy(sid) : NULL;
		if (sid && !queued[i]) {
			for (unsigned j = 0; j < i; j++) {
				MiniIOSurfaceDrop(queued[j]);
				queued[j] = NULL;
			}
			return false;
		}
	}
	for (unsigned i = 0; i < SWAP_LAYERS; i++) {
		auto &layer = layers[i];
		if (layer.surface != queued[i]) {
			MiniIOSurfaceDrop(layer.surface);
			layer.surface = queued[i] ? MiniIOSurfaceCopy(queued[i]->sid) : NULL;
		}
		if (!layer.surface) {
			layer = {};
		} else if (set & (1u << i)) {
			layer.enabled = swapWord(swap, SWAP_ENABLED(i));
			memcpy(layer.source, swap + SWAP_SOURCE(i), sizeof(layer.source));
			memcpy(layer.destination, swap + SWAP_DEST(i), sizeof(layer.destination));
			continue;
		}
		uint32_t sid = layer.surface ? layer.surface->sid : 0;
		memcpy(swap + SWAP_SURFACE(i), &sid, sizeof(sid));
		memcpy(swap + SWAP_ENABLED(i), &layer.enabled, sizeof(layer.enabled));
		memcpy(swap + SWAP_SOURCE(i), layer.source, sizeof(layer.source));
		memcpy(swap + SWAP_DEST(i), layer.destination, sizeof(layer.destination));
	}
	return true;
}
