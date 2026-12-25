/* PLQ110 handset-mic profile from Android ODM and the OnePlus 24851 audio DT.
 * The ODM ADC channel overrides take precedence over the codec DT defaults. */
#ifndef PLQ110_MIC_ROUTE_H
#define PLQ110_MIC_ROUTE_H

#include <stdint.h>

#define PLQ110_MIC_RATE        48000u
#define PLQ110_MIC_INPUT_BITS  24u
#define PLQ110_MIC_LPAIF       1u /* RXTX */
#define PLQ110_MIC_DMA_INTF    4u /* TX_3 is interface index 4 */
#define PLQ110_MIC_MAIN_SLOT   1u /* DEC1, AMIC1 */

struct plq110_mic_channel {
	uint8_t decimator;
	uint8_t smic_mux;
	uint8_t codec_port;
	uint8_t codec_mask;
	uint8_t master_port;
	uint8_t master_mask;
	uint8_t swr_offset;
	uint8_t swr_lane;
};

static const struct plq110_mic_channel plq110_handset_mic[] = {
	/* ADC4 / AMIC5: DEC0 reads SWR_MIC9 (mux index 10). */
	{ .decimator = 0, .smic_mux = 10, .codec_port = 1, .codec_mask = 0x02,
	  .master_port = 4, .master_mask = 0x02, .swr_offset = 0, .swr_lane = 2 },
	/* ADC1 / AMIC1: DEC1 reads SWR_MIC4 (mux index 5). */
	{ .decimator = 1, .smic_mux = 5, .codec_port = 0, .codec_mask = 0x01,
	  .master_port = 3, .master_mask = 0x01, .swr_offset = 0, .swr_lane = 1 },
};

#define PLQ110_MIC_CHANNELS (sizeof(plq110_handset_mic) / sizeof(plq110_handset_mic[0]))

static inline uint32_t
plq110_mic_dma_mask(void)
{
	uint32_t mask = 0;
	for (unsigned i = 0; i < PLQ110_MIC_CHANNELS; i++) mask |= 1u << plq110_handset_mic[i].decimator;
	return mask;
}

#endif
