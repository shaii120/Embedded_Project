#ifndef APP_H
#define APP_H

#include <pthread.h>
#include <stdatomic.h>
#include <alsa/asoundlib.h>
#include "config.h"

typedef enum
{
    APP_STATE_RUNNING,
    APP_STATE_SEARCHING,
    APP_STATE_WAITING
} AppMode;

typedef struct
{
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    atomic_bool running;

    atomic_int mode;
    int search_requested;

    double distance;
    int distance_valid;

    char audio_device_address[BLUETOOTH_ADDRESS_SIZE];
    pthread_mutex_t audio_mutex;
    snd_pcm_t *audio_handle;
} AppState;

int app_run(void);
int app_is_running(AppState *state);
AppMode app_get_mode(AppState *state);
void stop_app(AppState *);

#endif