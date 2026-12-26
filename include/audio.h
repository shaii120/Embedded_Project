#ifndef AUDIO_H
#define AUDIO_H

#include <alsa/asoundlib.h>

enum AUDIO_STATE {
    SILENCE,
    NOISE
};

int open_audio_device(snd_pcm_t **handle);
int play_beep(snd_pcm_t *handle, double duration, enum AUDIO_STATE is_beep);
void close_audio_device(snd_pcm_t *handle);

#endif