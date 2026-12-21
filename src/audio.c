#include <stdio.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <math.h>
#include <alsa/asoundlib.h>

#include "audio.h"

#define AUDIO_DEVICE "bluealsa:DEV=60:AB:D2:26:1A:26,PROFILE=a2dp"
#define SAMPLE_RATE 48000
#define FREQUENCY 1000
#define CHANNELS 2
#define BUFFER_SIZE 480
#define AMPLITUDE 10000
#define AUDIO_LATENCY_US 500000
#define TWO_PI 6.28318530717958647692

static int16_t audio_buffer[BUFFER_SIZE * CHANNELS];

static void generate_samples(snd_pcm_uframes_t frames,
                             snd_pcm_uframes_t start_frame)
{
    snd_pcm_uframes_t i;

    for (i = 0; i < frames; i++)
    {
        double phase = TWO_PI * FREQUENCY * (start_frame + i) / SAMPLE_RATE;
        int16_t sample = (int16_t)(AMPLITUDE * sin(phase));

        for(int channel=0; channel < CHANNELS; channel++)
            audio_buffer[i * CHANNELS + channel] = sample;
    }
}

static void generate_silence(snd_pcm_uframes_t frames)
{
    memset(audio_buffer, 0, frames * CHANNELS * sizeof(*audio_buffer));
}

static int write_buffer(snd_pcm_t *handle, const int16_t *buffer,
                        snd_pcm_uframes_t frames)
{
    snd_pcm_uframes_t written = 0;

    while (written < frames)
    {
        snd_pcm_sframes_t result = snd_pcm_writei(
            handle,
            buffer + written * CHANNELS,
            frames - written
        );

        if (result < 0)
        {
            int recovery = snd_pcm_recover(handle, result, 1);

            if (recovery < 0)
            {
                fprintf(stderr, "ALSA recovery failed: %s\n", snd_strerror(recovery));
                return -1;
            }
        }
        else if (result == 0)
        {
            fprintf(stderr, "ALSA write returned zero frames\n");
            return -1;
        }
        else
        {
            written += (snd_pcm_uframes_t)result;
        }
    }

    return 0;
}

static int play_segment(snd_pcm_t *handle, double duration, int is_beep)
{
    snd_pcm_uframes_t total_frames = (snd_pcm_uframes_t)(duration * SAMPLE_RATE);
    snd_pcm_uframes_t remaining = total_frames;
    snd_pcm_uframes_t frame_offset = 0;

    while (remaining > 0)
    {
        snd_pcm_uframes_t frames = remaining > BUFFER_SIZE ?
                                   BUFFER_SIZE : remaining;

        if (is_beep)
        {
            generate_samples(frames, frame_offset);
        }
        else
        {
            generate_silence(frames);
        }

        if (write_buffer(handle, audio_buffer, frames) < 0)
        {
            return -1;
        }

        remaining -= frames;
        frame_offset += frames;
    }

    return 0;
}

int open_audio_device(snd_pcm_t **handle)
{
    int result;

    if (handle == NULL)
    {
        return -1;
    }

    *handle = NULL;

    result = snd_pcm_open(handle, AUDIO_DEVICE, SND_PCM_STREAM_PLAYBACK, 0);

    if (result < 0)
    {
        fprintf(stderr, "Cannot open audio device: %s\n", snd_strerror(result));
        return -1;
    }

    result = snd_pcm_set_params(
        *handle,
        SND_PCM_FORMAT_S16_LE,
        SND_PCM_ACCESS_RW_INTERLEAVED,
        CHANNELS,
        SAMPLE_RATE,
        1,
        AUDIO_LATENCY_US
    );

    if (result < 0)
    {
        fprintf(stderr, "Cannot configure audio device: %s\n", snd_strerror(result));
        snd_pcm_close(*handle);
        *handle = NULL;
        return -1;
    }

    return 0;
}

int play_beep(snd_pcm_t *handle, double beep_duration, double silence_duration)
{
    if (handle == NULL || beep_duration < 0 || silence_duration < 0)
    {
        return -1;
    }

    if (play_segment(handle, beep_duration, 1) < 0)
    {
        return -1;
    }

    if (play_segment(handle, silence_duration, 0) < 0)
    {
        return -1;
    }

    return 0;
}

void close_audio_device(snd_pcm_t *handle)
{
    if (handle != NULL)
    {
        snd_pcm_drain(handle);
        snd_pcm_close(handle);
    }
}