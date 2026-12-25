/* AudioReach streaming interfaces for the PLQ110 LPASS transport. */
#ifndef ACE6_AUDIO_H
#define ACE6_AUDIO_H

#include <stdbool.h>
#include <stdint.h>
#include <mach/vm_types.h>

typedef bool (*ace6_audio_event_fn)(uint32_t src_port, uint32_t dst_port, uint32_t opcode,
    uint32_t token, const void *payload, uint32_t len);

#define ACE6_AUDIO_PLAYBACK_PORT 0x2001u
#define ACE6_AUDIO_CAPTURE_PORT  0x2002u

struct ace6_audio_transport {
	bool (*ready)(void);
	bool (*send)(const void *pkt, uint32_t len, uint32_t wait_ms,
	    uint32_t *rsp_opcode, uint32_t *rsp_words, uint32_t max_words);
	/* NULL detaches the handler and drains callbacks for the given port. Event
	 * handlers run while RX is serialized and must not call send or set_event. */
	void (*set_event)(uint32_t port, ace6_audio_event_fn handler);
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

/* The board owner supplies codec power, clocks, routing and PCM consumption.
 * Callbacks must remain valid until stop succeeds and must not recurse into
 * capture operations. PCM is 48 kHz interleaved S16. */
struct ace6_audio_capture_client {
	bool (*prepare_input)(void);
	bool (*start_input)(void);
	bool (*poll_input)(void);
	bool (*disable_input)(void);
	void (*receive)(const int16_t *frames, uint32_t count);
};

bool ace6_audio_capture_start(const struct ace6_audio_capture_client *client);
bool ace6_audio_capture_stop(void);
bool ace6_audio_capture_active(void);
bool ace6_audio_capture_ready(void);
void ace6_audio_capture_poll(void);

enum ace6_audio_prm_result {
	ACE6_AUDIO_PRM_APPLIED,
	ACE6_AUDIO_PRM_REJECTED,
	ACE6_AUDIO_PRM_UNCONFIRMED,
};

struct ace6_prm_resource;
enum ace6_audio_prm_result ace6_audio_capture_prm(const struct ace6_prm_resource *resource, bool acquire);

struct ace6_mic_input {
	bool (*prepare)(void);
	bool (*start)(void);
	bool (*poll)(void);
	bool (*disable)(void);
};

/* Registration, control and removal run in the board's ADSP service thread. */
bool ace6_audio_mic_publish(const struct ace6_mic_input *input);
void ace6_audio_mic_service(void);
void ace6_audio_mic_remove(void);
extern const struct ace6_mic_input ace6_plq110_mic;

void ace6_audio_dma_publish(const volatile void *address, uint32_t size);
extern const struct ace6_audio_transport ace6_adsp_transport;
bool ace6_adsp_glink_open(vm_offset_t smem, vm_offset_t ipcc, uint32_t desc,
    uint32_t tx, uint32_t tx_size, uint32_t rx, uint32_t rx_size);
bool ace6_adsp_glink_poll(void);
bool ace6_adsp_glink_watch(uint32_t *generation);
void ace6_motion_start(void);
void ace6_motion_poll(void);
void ace6_motion_stop(void);
void ace6_adsp_glink_abort(void);
void ace6_adsp_glink_close(void);
bool ace6_adsp_sysmon_stop(bool (*shutdown_ack)(void));
void ace6_adsp_speaker_init(void);
void ace6_adsp_speaker_stop(void);
bool ace6_adsp_speaker_can_return(void);
void annibale_audio_amp_release(void);
void ace6_audio_playback_release(void);

/* FastRPC is opt-in with ace6_motion=1. Its private context has two invoke slots. */
#define ACE6_FASTRPC_SLOT_BYTES 0x20000u
void ace6_adsp_fastrpc_start(void);
void ace6_adsp_fastrpc_stop(void);
bool ace6_fastrpc_dma_start(vm_offset_t *memory, uint64_t *iova);
bool ace6_motion_service_online(void);

#endif
