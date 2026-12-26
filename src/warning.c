#include <pthread.h>
#include <alsa/asoundlib.h>

#include "app.h"
#include "config.h"
#include "audio.h"
#include "warning.h"

static int wait_for_alert_distance(AppState *state, double *distance)
{
    pthread_mutex_lock(&state->mutex);

    while (state->running &&
           (!state->distance_valid || state->distance > ALERT_MAX_DISTANCE))
    {
        pthread_cond_wait(&state->cond, &state->mutex);
    }

    if (!state->running)
    {
        pthread_mutex_unlock(&state->mutex);
        return -1;
    }

    *distance = state->distance;

    pthread_mutex_unlock(&state->mutex);

    return 0;
}

static double calculate_beep_duration(double distance)
{
    double ratio;

    if (distance < ALERT_MIN_DISTANCE)
    {
        distance = ALERT_MIN_DISTANCE;
    }

    ratio = (distance - ALERT_MIN_DISTANCE) /
            (ALERT_MAX_DISTANCE - ALERT_MIN_DISTANCE);

    return MIN_BEEP_DURATION +
           ratio * (MAX_BEEP_DURATION - MIN_BEEP_DURATION);
}

void *warning_thread(void *arg)
{
    AppState *state = arg;
    enum AUDIO_STATE a_state = NOISE;
    snd_pcm_t *handle = NULL;
    double distance;
    double duration;

    if (open_audio_device(&handle) < 0)
    {
        stop_app(state);
        return NULL;
    }

    while (wait_for_alert_distance(state, &distance) == 0)
    {
        printf("Distance received: %.2f\n", distance);
        duration = calculate_beep_duration(distance);
        
        if (play_beep(handle, duration, a_state) < 0)
        {
            stop_app(state);
            break;
        }

        a_state = (a_state==NOISE) ? SILENCE : NOISE;
        printf("Beep completed\n");
    }

    close_audio_device(handle);

    return NULL;
}