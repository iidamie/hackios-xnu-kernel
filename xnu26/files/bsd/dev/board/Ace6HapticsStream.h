/*
 * Adapted from K90 annibale_haptic_stream.inc by iola1999 (25dc261cfe4d).
 * Keep the carrier-weighted envelope at the PLQ110's open-loop period. K90's
 * off-resonance drive and separate transient voltage use its own motor limits.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { HAP_SAMPLE_RATE = 48000, HAP_RING = 16, HAP_SILENT = 128 };

struct hap_stream {
	uint8_t ring[HAP_RING];
	unsigned head, tail;
	uint32_t elapsed, peak, previous_step, step, top;
	int32_t last;
	int8_t sign;
	bool burst, crossed;
};

static void
hap_stream_period(struct hap_stream *s)
{
	uint32_t amplitude = 0;
	if (s->peak > HAP_SILENT) {
		uint32_t step = s->crossed || s->step >= s->previous_step ? s->step : s->previous_step;
		/* K90's |x[n]-x[n-1]| * sample_rate / (2*pi*f0), bounded by peak. */
		uint32_t strength = (uint64_t)step * HAP_SAMPLE_RATE * HAP_PERIOD_US / 6283185;
		s->top = s->top > s->peak ? s->top : s->peak;
		strength = strength < s->top ? strength : s->top;
		amplitude = (strength * 255 + 16384) >> 15;
		amplitude = amplitude != 0 ? amplitude : 1;
	} else {
		s->burst = false;
	}
	if (s->head - s->tail == HAP_RING) {
		s->tail++;  /* stale actuator output cannot catch up by extending a burst */
	}
	s->ring[s->head++ % HAP_RING] = (uint8_t)amplitude;
	s->previous_step = s->step;
	s->step = s->peak = 0;
	s->crossed = false;
}

static void
hap_stream_push(struct hap_stream *s, const int16_t *pcm, unsigned count)
{
	for (unsigned i = 0; i < count; i++) {
		int32_t sample = pcm[i];
		uint32_t peak = sample < 0 ? -sample : sample;
		uint32_t step = sample > s->last ? sample - s->last : s->last - sample;
		s->last = sample;
		if (!s->burst) {
			if (peak <= HAP_SILENT) {
				continue;
			}
			s->burst = true;
			s->elapsed = s->top = s->previous_step = 0;
			s->sign = 0;
		}
		if (peak > HAP_SILENT) {
			int8_t sign = sample < 0 ? -1 : 1;
			s->crossed |= s->sign != 0 && s->sign != sign;
			s->sign = sign;
		}
		s->peak = peak > s->peak ? peak : s->peak;
		s->step = step > s->step ? step : s->step;
		s->elapsed += 1000000;
		if (s->elapsed >= HAP_PERIOD_US * HAP_SAMPLE_RATE) {
			s->elapsed -= HAP_PERIOD_US * HAP_SAMPLE_RATE;
			hap_stream_period(s);
		}
	}
}

static void
hap_stream_end(struct hap_stream *s)
{
	if (s->burst) {
		hap_stream_period(s);
		s->burst = false;
	}
	s->last = 0;
}

static bool
hap_stream_take(struct hap_stream *s, uint8_t *amplitude)
{
	if (s->head == s->tail) {
		return false;
	}
	*amplitude = s->ring[s->tail++ % HAP_RING];
	return true;
}
