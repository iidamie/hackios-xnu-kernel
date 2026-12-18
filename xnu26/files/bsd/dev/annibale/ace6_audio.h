/* AudioReach playback interface for the PLQ110 LPASS transport. */
#ifndef ACE6_AUDIO_H
#define ACE6_AUDIO_H

#include <stdbool.h>
#include <stdint.h>
#include <mach/vm_types.h>

typedef bool (*ace6_audio_event_fn)(uint32_t src_port, uint32_t dst_port, uint32_t opcode,
    uint32_t token, const void *payload, uint32_t len);

struct ace6_audio_transport {
	bool (*ready)(void);
	bool (*send)(const void *pkt, uint32_t len, uint32_t wait_ms,
	    uint32_t *rsp_opcode, uint32_t *rsp_words, uint32_t max_words);
	void (*set_event)(ace6_audio_event_fn handler);
};

/* The adapter owns a 64 KiB DMA mapping for the LPASS stream.
 * Stop playback before shutting down the DSP; keep its DMA mapped until DSP shutdown.
 */
bool ace6_audio_playback_start(const struct ace6_audio_transport *adapter,
    volatile uint8_t *dma, uint64_t dsp_dma_address);
bool ace6_audio_playback_active(void);
bool ace6_audio_playback_alive(void);
bool ace6_audio_playback_stop(void);
void ace6_audio_playback_close(void);

void ace6_audio_dma_publish(const volatile void *address, uint32_t size);
extern const struct ace6_audio_transport ace6_adsp_transport;
bool ace6_adsp_glink_open(vm_offset_t smem, vm_offset_t ipcc, uint32_t desc,
    uint32_t tx, uint32_t tx_size, uint32_t rx, uint32_t rx_size);
bool ace6_adsp_glink_poll(void);
void ace6_adsp_glink_abort(void);
void ace6_adsp_glink_close(void);
bool ace6_adsp_sysmon_stop(bool (*shutdown_ack)(void));
void ace6_adsp_speaker_init(void);
void ace6_adsp_speaker_stop(void);
bool ace6_adsp_speaker_can_return(void);
void annibale_audio_amp_release(void);
void ace6_audio_playback_release(void);

#endif
