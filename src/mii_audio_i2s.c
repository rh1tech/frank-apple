/*
 * mii_audio_i2s.c
 * 
 * Apple IIe speaker sound for RP2350
 * Speaker samples to frank-sdk audio (I2S, PWM or HDMI)
 */
#include "mii_audio_i2s.h"

#include <stdio.h>
#include <string.h>
#include "debug_log.h"

#include <pico/stdlib.h>
#include <pico/stdlib.h>
#include <hardware/dma.h>
#include <hardware/gpio.h>
#include <hardware/clocks.h>

#include "mii_audio.h"
#include "frank/audio.h"
#include "apple_settings.h"


//=============================================================================
// Configuration
//=============================================================================

// Speaker volume (0-255, controls amplitude of 1-bit clicks)
#define SPEAKER_VOLUME          192

// Mockingboard volume (0-255)
#define MOCKINGBOARD_VOLUME     255

// Low-pass filter for speaker to soften clicks
#define SPEAKER_LOW_PASS        1

//=============================================================================
// State
//=============================================================================

// Sample buffer for apple2ts-style audio generation
// Algorithm from Kent Dickey: accumulate fractional contributions per sample
/* The writer leads the reader by SAMPLE_BUFFER_OFFSET plus at most one frame
 * of clicks (17030 cycles, ~736 samples at 44.1 kHz): ~1250 samples. */
#define SAMPLE_BUFFER_SIZE 2048  // 46 ms at 44100 Hz
#define SAMPLE_BUFFER_OFFSET 512 // Playback lags behind writes by this many samples (~12 ms)

static struct {
    // Circular buffer of sample contributions
    // Each entry is fixed-point 8.8: positive = HIGH, negative = LOW
    // Range: -256 (all LOW) to +256 (all HIGH)
    int16_t samples[SAMPLE_BUFFER_SIZE];
    
    // Write position (where next click contribution goes)
    uint32_t write_index;
    
    // Read position (where playback reads from)
    uint32_t read_index;
    
    // Current sample position (fractional, in 16.16 fixed point)
    // MUST be uint64_t to handle large cycle counts!
    uint64_t curr_sample_frac;
    
    // Speaker value: +256 for HIGH, -256 for LOW
    int speaker_value;
    
    // Sampling rate ratio: samples per CPU cycle (16.16 fixed point)
    // 44100 / 1020484 ≈ 0.0432 ?
    uint32_t samples_per_cycle_frac;
    
} sample_buffer;

static struct {
    bool initialized;
    
    // For visualization
    int16_t speaker_sample;
    
    // Mockingboard state
    bool mockingboard_enabled;
    int16_t mockingboard_left;
    int16_t mockingboard_right;
    
    // Timing
    uint32_t cycles_per_sample;         // CPU cycles per audio sample (~23 at 44100Hz) ?
    
} audio_state;

//=============================================================================
// Implementation
//=============================================================================

bool mii_audio_i2s_init(void)
{
    if (audio_state.initialized) {
        return true;
    }
    
    // Clear state
    memset(&audio_state, 0, sizeof(audio_state));

    if (frank_audio_init((frank_audio_out_t)settings_audio_output(), MII_I2S_SAMPLE_RATE) < 0) {
        printf("Audio initialization failed\n");
        return false;
    }
    frank_audio_set_volume(16 - settings_volume());
    
    
    // Initialize sample buffer (apple2ts style)
    memset(&sample_buffer, 0, sizeof(sample_buffer));
    sample_buffer.write_index = SAMPLE_BUFFER_OFFSET;
    sample_buffer.read_index = 0;
    sample_buffer.curr_sample_frac = 0;
    sample_buffer.speaker_value = 256;  // Start HIGH (256 = +1.0 in 8.8 fixed point)
    
    // Calculate samples per CPU cycle as 16.16 fixed point
    // 11025 / 1020484 ≈ 0.0432, in 16.16 fixed point = 2831/2 ?
    sample_buffer.samples_per_cycle_frac = (uint32_t)(((uint64_t)MII_I2S_SAMPLE_RATE << 16) / 1020484ULL);
    
    // Initialize speaker state
    audio_state.speaker_sample = 0;
    
    // Calculate cycles per sample (will be updated with actual CPU speed)
    // Default: 1.023 MHz Apple II clock / 22050 Hz = ~23.2 cycles per sample
    audio_state.cycles_per_sample = 1023000 / MII_I2S_SAMPLE_RATE;
    
    audio_state.initialized = true;
    
    return true;
}

void mii_audio_i2s_shutdown(void)
{
    if (!audio_state.initialized) {
        return;
    }
    
    audio_state.initialized = false;
}

bool mii_audio_i2s_is_init(void)
{
    return audio_state.initialized;
}

bool mii_audio_set_output(int output)
{
    if (!audio_state.initialized || !settings_output_available(output))
        return false;
    int previous = settings_audio_output();
    if (frank_audio_switch((frank_audio_out_t)output, MII_I2S_SAMPLE_RATE) >= 0)
        return true;
    if (frank_audio_switch((frank_audio_out_t)previous, MII_I2S_SAMPLE_RATE) < 0)
        printf("Audio restore failed\n");
    return false;
}

// Apple2ts-style speaker click handling
// Process clicks immediately, filling the sample buffer with contributions
void mii_audio_speaker_click(uint64_t cycle)
{
    if (!audio_state.initialized) {
        return;
    }
    
    // Convert CPU cycle to sample number
    // sampling = 44100 / 1020484 ≈ 0.0432 ?
    // In 16.16 fixed point: 44100 * 65536 / 1020484 ≈ 2831 ?
    uint64_t new_sample_frac = cycle * sample_buffer.samples_per_cycle_frac;
    uint64_t new_sample = new_sample_frac >> 16;
    
    // Calculate delta from last click position
    uint64_t curr_sample = sample_buffer.curr_sample_frac >> 16;
    int64_t delta = (int64_t)(new_sample - curr_sample);
    
    // Sanity check: if delta is negative or zero, just toggle speaker
    if (delta <= 0) {
        sample_buffer.speaker_value = -sample_buffer.speaker_value;
        return;
    }
    
    // If delta is very large (> SAMPLE_BUFFER_OFFSET), this is a new sound after silence
    // Reset positions relative to read position
    if (delta > SAMPLE_BUFFER_OFFSET) {
        // Set write position just ahead of current read position
        sample_buffer.write_index = (sample_buffer.read_index + SAMPLE_BUFFER_OFFSET) % SAMPLE_BUFFER_SIZE;
        // Update curr_sample_frac so next click has correct delta
        sample_buffer.curr_sample_frac = new_sample_frac;
        sample_buffer.speaker_value = -sample_buffer.speaker_value;
        return;
    }
    
    // Fill the sample buffer from current write position to new position
    int value = sample_buffer.speaker_value;
    uint32_t fill_count = (uint32_t)delta;
    uint32_t idx = sample_buffer.write_index;
    
    // Fill samples with current speaker value
    for (uint32_t i = 0; i < fill_count && i < SAMPLE_BUFFER_SIZE; i++) {
        sample_buffer.samples[idx] = value;
        idx = (idx + 1) % SAMPLE_BUFFER_SIZE;
        
        // Safety: don't overrun read position
        if (idx == sample_buffer.read_index) {
            // About to overwrite unread data - adjust read position
            sample_buffer.read_index = (sample_buffer.read_index + 1) % SAMPLE_BUFFER_SIZE;
        }
    }
    
    // Update state
    sample_buffer.write_index = idx;
    sample_buffer.curr_sample_frac = new_sample_frac;
    
    // Toggle speaker for next segment
    sample_buffer.speaker_value = -sample_buffer.speaker_value;
}

void mii_audio_mockingboard_sample(int16_t left, int16_t right)
{
    audio_state.mockingboard_left = left;
    audio_state.mockingboard_right = right;
}

void mii_audio_mockingboard_enable(bool enable)
{
    audio_state.mockingboard_enabled = enable;
}

int16_t mii_audio_get_speaker_level(void)
{
    return audio_state.speaker_sample;
}

void mii_audio_sync_cycle(uint64_t cpu_cycle)
{
    if (!audio_state.initialized) {
        return;
    }
    
    // Reset sample buffer state
    memset(sample_buffer.samples, 0, sizeof(sample_buffer.samples));
    sample_buffer.write_index = SAMPLE_BUFFER_OFFSET;
    sample_buffer.read_index = 0;
    sample_buffer.curr_sample_frac = (cpu_cycle * sample_buffer.samples_per_cycle_frac);
    sample_buffer.speaker_value = 256;  // Start HIGH
}

// Clamp to int16_t range
static inline int16_t clamp_s16(int32_t v)
{
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}


int mii_audio_update(uint64_t current_cycle, uint64_t cycles_per_second)
{
    if (!audio_state.initialized) {
        return 0;
    }
    
    (void)current_cycle;  // Not used - we read from sample buffer directly
    (void)cycles_per_second;
    
    int total_samples = 0;
    uint32_t samples[256];
    static int16_t last_sample;
    unsigned free_frames = frank_audio_free();
    while (free_frames) {
        unsigned count = free_frames < 256 ? free_frames : 256;
        for (unsigned i = 0; i < count; i++) {
            if (sample_buffer.read_index != sample_buffer.write_index) {
                last_sample = sample_buffer.samples[sample_buffer.read_index];
                sample_buffer.samples[sample_buffer.read_index] = 0;
                sample_buffer.read_index = (sample_buffer.read_index + 1) % SAMPLE_BUFFER_SIZE;
            }
            /* The speaker holds its last level, so silence is a constant
             * +-24576: a DC-blocking high-pass (about 28 Hz) takes it out,
             * as the real speaker's coupling does. Tones keep their swing. */
            static int32_t dc_in, dc_out;
            int32_t raw = last_sample * ((SPEAKER_VOLUME * 128) / 256);
            int32_t value = raw - dc_in + ((dc_out * 255) >> 8);
            dc_in = raw;
            dc_out = value;
            audio_state.speaker_sample = clamp_s16(value);
            int32_t left = value, right = value;
            if (audio_state.mockingboard_enabled) {
                left += (audio_state.mockingboard_left * MOCKINGBOARD_VOLUME) / 256;
                right += (audio_state.mockingboard_right * MOCKINGBOARD_VOLUME) / 256;
            }
            samples[i] = (uint16_t)clamp_s16(left) |
                         ((uint32_t)(uint16_t)clamp_s16(right) << 16);
        }
        unsigned written = frank_audio_write(samples, count);
        total_samples += written;
        if (written != count)
            break;
        free_frames -= written;
    }
    
    return total_samples;
}

// Test beep generator - plays a square wave beep
