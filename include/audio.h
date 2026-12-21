#ifndef AUDIO_H
#define AUDIO_H

#include <alsa/asoundlib.h>

int open_audio_device(snd_pcm_t **handle);

int play_beep(snd_pcm_t *handle, double beep_duration,
              double silence_duration);

void close_audio_device(snd_pcm_t *handle);

#endif