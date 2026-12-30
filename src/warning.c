#include <pthread.h>

#include "app.h"
#include "config.h"
#include "audio.h"
#include "warning.h"

static int wait_for_alert_distance(AppState *state, double *distance)
{
    pthread_mutex_lock(&state->mutex);

    while (app_is_running(state) &&
            (app_get_mode(state) != APP_STATE_RUNNING ||
                !state->distance_valid ||
                state->distance > ALERT_MAX_DISTANCE ||
                state->audio_handle == NULL)
        )
    {
        if (pthread_cond_wait(&state->cond, &state->mutex) != 0)
        {
            pthread_mutex_unlock(&state->mutex);
            return -1;
        }
    }

    if (!app_is_running(state))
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

static int play_warning(AppState *state, double duration, enum AUDIO_STATE audio_state)
{
    int status;

    pthread_mutex_lock(&state->audio_mutex);

    if (state->audio_handle == NULL)
    {
        pthread_mutex_unlock(&state->audio_mutex);
        return 1;
    }

    status = play_beep(state->audio_handle, duration, audio_state);

    pthread_mutex_unlock(&state->audio_mutex);

    return status;
}

void *warning_thread(void *arg)
{
    AppState *state = arg;
    enum AUDIO_STATE a_state = NOISE;
    double distance;
    double duration;
    int status;

    while (wait_for_alert_distance(state, &distance) == 0)
    {
        printf("Distance received: %.2f\n", distance);
        duration = calculate_beep_duration(distance);
        status = play_warning(state, duration, a_state);

        if (status == 0)
        {
            a_state = (a_state == NOISE) ? SILENCE : NOISE;
        }
        else if (status < 0)
        {
            stop_app(state);
        }
    }

    return NULL;
}