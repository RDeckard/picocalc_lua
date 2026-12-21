#include "sound.h"
#include "hardware/pwm.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/clocks.h"
#include "pico/time.h"
#include <stdio.h>
#include <math.h>

#include "samples.h"

static uint sound_slice;
static uint32_t sound_wrap_value;

static int sound_dma_chan;
static int sound_dma_timer;
static dma_channel_config sound_dma_config;

#define SOUND_BUFFER_SIZE 1024
// one buffer plays while the other is filled
#define SOUND_BUFFER_COUNT 2
static uint16_t sound_buffer[SOUND_BUFFER_COUNT][SOUND_BUFFER_SIZE];
static uint8_t sound_buffer_select;
static absolute_time_t buffer_time_corrector;

static sound_channel_t sound_chs[CHANNELS];
static sound_channel_t schedule_chs[CHANNELS];

#define SGN(x) (x > 0 ? 1 : (x < 0 ? -1 : 0))
#define ABS(x) (x > 0 ? x : -x)
#define CLAMP(x, a, b) (x < a ? a : (x > b ? b : x))

static int16_t sound_process(sound_channel_t* ch) {
	float amp;

	// ADSR calculation
	if (ch->counter <= ch->attack_cnt) {
		amp = (float)ch->counter / (float)ch->attack_cnt;
	} else if (ch->counter <= ch->attack_cnt + ch->decay_cnt) {
		amp = 1.0f - (float)(ch->counter - ch->attack_cnt) / (float)ch->decay_cnt * (1.0f - ch->sustain);
	} else if (ch->counter_released > 0) {
		if (ch->counter >= ch->counter_released + ch->release_cnt) {
			amp = 0;
			ch->playing = false;
		} else if (ch->counter >= ch->counter_released) {
			amp = ch->sustain - (float)(ch->counter - ch->counter_released) / (float)ch->release_cnt * ch->sustain;
		}
	} else if (ch->sustain == 0) {
			amp = 0;
			ch->playing = false;
	} else {
		amp = ch->sustain;
	}
	ch->counter++;
	
	uint32_t sample_pos = (ch->sample_pos / PITCH_RESOLUTION) + (ch->table_pos * ch->sample_len);
	int16_t out = ch->sample[sample_pos] * amp * ch->volume;
	if (ch->bandpass_f > 0) {
		ch->bandpass_low += ch->bandpass_f * ch->bandpass_band;
		ch->bandpass_band += ch->bandpass_f * (out - ch->bandpass_low - ch->bandpass_q * ch->bandpass_band);
		// the band's centre comes out amplified by the resonance, which can pass full scale
		out = CLAMP(ch->bandpass_band, INT16_MIN, INT16_MAX);
	}
	if (ch->lowpass_k > 0) {
		ch->lowpass_out += (out - ch->lowpass_out) * ch->lowpass_k;
		out = ch->lowpass_out;
	}
	if (ch->slide_cnt > 0) {
		ch->slide_cnt--;
		ch->slide_fine += ch->slide_step;
		ch->sample_pos_increment = ch->slide_fine >> 16;
	}
	ch->sample_pos += ch->sample_pos_increment;

	if (ch->sample_pos / PITCH_RESOLUTION >= ch->sample_len) {
		if (ch->table_mode == TABLE_SINGLE) ch->playing = false;
		else ch->sample_pos %= ch->sample_len * PITCH_RESOLUTION;
	}
	
	if (ch->table_mode != TABLE_SINGLE) {
		if (ch->table_playrate != 0 && ch->counter % ABS(ch->table_playrate) == 0) {
			// signed, as a step down from the table's first wave must not wrap round to its far end
			int pos = ch->table_pos + SGN(ch->table_playrate);
			if ((SGN(ch->table_playrate) == 1 && pos >= ch->table_end) ||
					SGN(ch->table_playrate) == -1 && pos <= ch->table_start) {
				switch (ch->table_mode) {
					case TABLE_ONESHOT:
						pos -= SGN(ch->table_playrate);
						ch->table_playrate = 0;
						break;
					case TABLE_PINGPONG:
						pos -= SGN(ch->table_playrate);
						ch->table_playrate *= -1;
						break;
					case TABLE_LOOP:
						pos = (ch->table_playrate > 0 ? ch->table_start : ch->table_end);
						break;
				}
			}
			ch->table_pos = CLAMP(pos, ch->table_start, ch->table_end);
		}
	}

	return out;
}

static void sound_fillbuffer(uint16_t* buffer) {
	for (uint16_t i = 0; i < SOUND_BUFFER_SIZE; i++) {
		int32_t out = BITDEPTH / 2 + 1;
		for (uint8_t n = 0; n < CHANNELS; n++) {
			if (schedule_chs[n].start_at > 0 && i >= schedule_chs[n].start_at) {
				schedule_chs[n].start_at = -1;
				sound_chs[n] = schedule_chs[n];
			}
			sound_channel_t *ch = &sound_chs[n];
			if (ch->playing) {
				out += sound_process(ch);
			}
		}
		out = CLAMP(out, 0, BITDEPTH);
		buffer[i] = (sound_wrap_value-1) * out / (BITDEPTH);
	}
}

static void sound_initialbuffer(uint16_t* buffer) {
	// ramp from 0 to dc middle to diminish pop when booting
	for (uint16_t i = 0; i < SOUND_BUFFER_SIZE; i++) {
		buffer[i] = (sound_wrap_value-1)/2 * i / SOUND_BUFFER_SIZE;
	}
}

static void sound_dma_handler(void) {
	dma_channel_acknowledge_irq1(sound_dma_chan);
	dma_channel_set_read_addr(sound_dma_chan, sound_buffer[sound_buffer_select], true);
	sound_buffer_select = (sound_buffer_select + 1) % SOUND_BUFFER_COUNT;
	buffer_time_corrector = get_absolute_time();
	sound_fillbuffer(sound_buffer[sound_buffer_select]);
}

// Even an empty mixer normally wakes core 0 once per buffer. Finish
// the current transfer and leave the PWM at its silent midpoint.
bool sound_pause(void) {
	irq_set_enabled(DMA_IRQ_1, false);
	absolute_time_t deadline = make_timeout_time_ms(150);
	while (dma_channel_is_busy(sound_dma_chan)) {
		if (time_reached(deadline)) {
			irq_set_enabled(DMA_IRQ_1, true);
			return false;
		}
		tight_loop_contents();
	}
	dma_channel_acknowledge_irq1(sound_dma_chan);
	irq_clear(DMA_IRQ_1);
	pwm_set_both_levels(sound_slice, sound_wrap_value / 2, sound_wrap_value / 2);
	return true;
}

void sound_resume(void) {
	sound_dma_handler();
	irq_set_enabled(DMA_IRQ_1, true);
}

void sound_init() {
	gpio_set_function(AUDIO_PIN_L, GPIO_FUNC_PWM);
	gpio_set_function(AUDIO_PIN_R, GPIO_FUNC_PWM);
	sound_slice = pwm_gpio_to_slice_num(AUDIO_PIN_L); // 26 and 27 are in same slice, different channels
	sound_wrap_value = 1024;
	pwm_set_clkdiv_int_frac(sound_slice, 1, 0);
	pwm_set_wrap(sound_slice, sound_wrap_value-1);

	sound_dma_chan = dma_claim_unused_channel(true);
	sound_dma_timer = dma_claim_unused_timer(true);
	sound_dma_config = dma_channel_get_default_config(sound_dma_chan);
	channel_config_set_transfer_data_size(&sound_dma_config, DMA_SIZE_16); // PWM HW register is 32bit, sending 16bit relpicates same sound on both channels
	channel_config_set_read_increment(&sound_dma_config, true);
	channel_config_set_write_increment(&sound_dma_config, false);
	channel_config_set_dreq(&sound_dma_config, dma_get_timer_dreq(sound_dma_timer));
	sound_setclk();

	dma_channel_configure(
		sound_dma_chan,
		&sound_dma_config,
		&pwm_hw->slice[sound_slice].cc,
		0,
		SOUND_BUFFER_SIZE,
		false
	);

	pwm_set_enabled(sound_slice, true);

	for (int i = 0; i < CHANNELS; i++) {
		sound_chs[i].playing = false;
		schedule_chs[i].start_at = -1;
	}

	dma_channel_set_irq1_enabled(sound_dma_chan, true);
	irq_set_exclusive_handler(DMA_IRQ_1, sound_dma_handler);
	irq_set_priority(DMA_IRQ_1, PICO_DEFAULT_IRQ_PRIORITY - 10);
	irq_set_enabled(DMA_IRQ_1, true);

	sound_buffer_select = 0;
	sound_initialbuffer(sound_buffer[sound_buffer_select]);
	sound_dma_handler();
}

void sound_setclk() {
	// https://github.com/tannewt/circuitpython/blob/191b143e7ba3b9f5786996cbffb42e2460f1c14d/ports/raspberrypi/common-hal/audiopwmio/PWMAudioOut.c#L178
  uint32_t sample_rate = BITRATE;
	uint32_t system_clock = frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS)*1000;
	uint32_t best_numerator = 0;
	uint32_t best_denominator = 0;
	uint32_t best_error = system_clock;
	for (uint32_t denominator = 0xffff; denominator > 0; denominator--) {
		uint32_t numerator = (denominator * sample_rate) / system_clock;
		uint32_t remainder = (denominator * sample_rate) % system_clock;
		if (remainder > (system_clock / 2)) {
			numerator += 1;
			remainder = system_clock - remainder;
		}
		if (remainder < best_error) {
			best_denominator = denominator;
			best_numerator = numerator;
			best_error = remainder;
			// Stop early if we can't do better.
			if (remainder == 0) {
				break;
			}
		}
	}
	dma_timer_set_fraction(sound_dma_timer, best_numerator, best_denominator);
}

static inline int16_t get_sampletime_correction() {
	return absolute_time_diff_us(buffer_time_corrector, get_absolute_time()) * (float)((float)BITRATE / 1000000.0f);
}

void sound_playnote(uint8_t ch, int note, instrument_t *inst) {
	if (ch >= CHANNELS) return;

	const float pitches[] = {
		1.0,
		1.0594,
		1.1224,
		1.1892,
		1.2599,
		1.3348,
		1.4142,
		1.4983,
		1.5874,
		1.6817,
		1.7817,
		1.8877,
	};

	float pitch = pitches[note % 12];
	int8_t octave = note / 12 - 3;
	if (octave < 0)
		pitch /= pow(2, -octave);
	else
		pitch *= pow(2, octave);
	sound_playpitch(ch, pitch, inst);
}

void sound_playpitch(uint8_t ch, float pitch, instrument_t *inst) {
	if (ch >= CHANNELS) return;
	if (inst->wave >= sound_getsamplecount()) return;

	const int16_t *sample = sample_waves[inst->wave];
	schedule_chs[ch].sample = (sample + 3);
	schedule_chs[ch].sample_len = (uint16_t)*(sample + 1);
	schedule_chs[ch].sample_pos = 0;
	schedule_chs[ch].counter = 0;
	schedule_chs[ch].counter_released = 0;
	schedule_chs[ch].playing = false;
	schedule_chs[ch].volume = CLAMP(inst->volume, 0.0, 1.0);
	schedule_chs[ch].attack_cnt = inst->attack * BITRATE / 1000;
	schedule_chs[ch].decay_cnt = inst->decay * BITRATE / 1000;
	schedule_chs[ch].sustain = CLAMP(inst->sustain, 0.0, 1.0);
	schedule_chs[ch].release_cnt = inst->release * BITRATE / 1000;

	schedule_chs[ch].table_len = (uint16_t)*(sample);
	schedule_chs[ch].table_mode = inst->table_mode;
	schedule_chs[ch].table_start = inst->table_start % schedule_chs[ch].table_len;
	schedule_chs[ch].table_end = inst->table_end % schedule_chs[ch].table_len;
	schedule_chs[ch].table_pos = schedule_chs[ch].table_start;
	schedule_chs[ch].table_playcount = 0;
	schedule_chs[ch].table_playrate = inst->table_playrate;

	if (schedule_chs[ch].table_start > schedule_chs[ch].table_end) {
		uint16_t tmp = schedule_chs[ch].table_start;
		schedule_chs[ch].table_start = schedule_chs[ch].table_end;
		schedule_chs[ch].table_end = tmp;
		schedule_chs[ch].table_playrate *= -1;
	}

	float increment = pitch * (uint16_t)*(sample + 2)/1000 * PITCH_RESOLUTION;
	schedule_chs[ch].sample_pos_increment = CLAMP(increment, 0, UINT16_MAX);

	// 16.16 fixed point, so that a slow slide does not stall on rounding
	schedule_chs[ch].slide_cnt = inst->slide == 1.0f ? 0 : inst->slide_time * BITRATE / 1000;
	if (schedule_chs[ch].slide_cnt > 0) {
		float target = increment * inst->slide;
		target = CLAMP(target, 0, UINT16_MAX);
		schedule_chs[ch].slide_fine = (uint32_t)schedule_chs[ch].sample_pos_increment << 16;
		schedule_chs[ch].slide_step = (target - schedule_chs[ch].sample_pos_increment) * 65536.0f / schedule_chs[ch].slide_cnt;
	}

	// a state-variable filter is only stable with its centre well below the sample rate
	float centre = inst->bandpass < BITRATE / 8 ? inst->bandpass : BITRATE / 8;
	schedule_chs[ch].bandpass_f = centre > 0 ? 2.0f * sinf(3.1416f * centre / BITRATE) : 0;
	schedule_chs[ch].bandpass_q = 1.0f / (inst->resonance > 0.5f ? inst->resonance : 0.5f);
	schedule_chs[ch].bandpass_low = 0;
	schedule_chs[ch].bandpass_band = 0;

	schedule_chs[ch].lowpass_k = inst->lowpass > 0 ? 1.0f - expf(-6.2832f * inst->lowpass / BITRATE) : 0;
	schedule_chs[ch].lowpass_out = 0;

	// set last, since the interrupt takes the note as soon as it sees these
	schedule_chs[ch].playing = true;
	schedule_chs[ch].start_at = get_sampletime_correction();
}

void sound_off(uint8_t ch) {
	if (ch >= CHANNELS) return;

	if (sound_chs[ch].playing && sound_chs[ch].counter_released == 0) {
		sound_chs[ch].counter_released = sound_chs[ch].counter;
	}
}

void sound_stop(uint8_t ch) {
	if (ch >= CHANNELS) return;

	// with it, a note set to start within the buffer now being filled
	schedule_chs[ch].start_at = -1;
	sound_chs[ch].playing = false;
}

void sound_setvolume(uint8_t ch, float volume, bool relative) {
	if (ch >= CHANNELS) return;

	if (sound_chs[ch].playing) {
		if (relative) {
			sound_chs[ch].volume = CLAMP(sound_chs[ch].volume + volume, 0.0, 1.0);
		} else {
			sound_chs[ch].volume = CLAMP(volume, 0.0, 1.0);
		}
	}
}

void sound_setpitch(uint8_t ch, float pitch, bool relative) {
	if (ch >= CHANNELS) return;

	if (sound_chs[ch].playing) {
		sound_chs[ch].slide_cnt = 0;
		if (relative) {
			sound_chs[ch].sample_pos_increment += pitch * PITCH_RESOLUTION;
		} else {
			sound_chs[ch].sample_pos_increment = pitch * PITCH_RESOLUTION;
		}
	}
}

void sound_stopall() {
	for (int n = 0; n < CHANNELS; n++) {
		schedule_chs[n].start_at = -1;
		sound_chs[n].playing = false;
	}
}

const int16_t* sound_getsampledata(uint8_t wave, uint16_t* table_len, uint16_t* sample_len) {
	const int16_t *sample = sample_waves[wave];
	if (table_len) *table_len = (uint16_t)*(sample);
	if (sample_len) *sample_len = (uint16_t)*(sample+1);
	return (sample+2);
}

uint8_t sound_getsamplecount() {
	return sizeof(sample_waves)/sizeof(void*);
}