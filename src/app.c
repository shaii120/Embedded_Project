#include <stdio.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>

#include "app.h"
#include "audio.h"
#include "config.h"
#include "sensor.h"
#include "warning.h"
#include "button.h"
#include "bluetooth.h"
#include "led.h"

#define APP_WAIT_INTERVAL_MS 100

typedef void *(*ThreadFunction)(void *);

static volatile sig_atomic_t signal_stop_requested;

static void set_audio_device(AppState *state, snd_pcm_t *new_handle)
{
    pthread_mutex_lock(&state->mutex);
    pthread_mutex_lock(&state->audio_mutex);

    if (state->audio_handle != NULL)
    {
        close_audio_device(state->audio_handle);
    }

    state->audio_handle = new_handle;

    pthread_mutex_unlock(&state->audio_mutex);

    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->mutex);
}

static void handle_signal(int signal)
{
    (void)signal;
    signal_stop_requested = 1;
}

static int initialize_state(AppState *state)
{
    atomic_init(&state->running, 1);
    atomic_init(&state->mode, APP_STATE_RUNNING);
    state->search_requested = 0;
    state->distance = SENSOR_INVALID_DISTANCE;
    state->distance_valid = 0;
    state->audio_handle = NULL;
    state->audio_device_address[0] = '\0';

    if (pthread_mutex_init(&state->mutex, NULL) != 0)
    {
        fprintf(stderr, "Failed to initialize mutex\n");
        return -1;
    }

    if (pthread_cond_init(&state->cond, NULL) != 0)
    {
        fprintf(stderr, "Failed to initialize condition variable\n");
        pthread_mutex_destroy(&state->mutex);
        return -1;
    }

    if (pthread_mutex_init(&state->audio_mutex, NULL) != 0)
    {
        fprintf(stderr, "Failed to initialize audio mutex\n");
        pthread_cond_destroy(&state->cond);
        pthread_mutex_destroy(&state->mutex);
        return -1;
    }

    return 0;
}

static void initialize_audio_device(AppState *state)
{
    char address[BLUETOOTH_ADDRESS_SIZE];
    snd_pcm_t *handle = NULL;

    if (get_connected_audio_device(address, sizeof(address)) != 0)
    {
        printf("No connected audio device found\n");
        return;
    }

    snprintf(state->audio_device_address, sizeof(state->audio_device_address), "%s", address);

    if (open_audio_device(&handle, address) != 0)
    {
        fprintf(stderr, "Failed to open audio device\n");
        return;
    }

    set_audio_device(state, handle);

    printf("Audio device initialized: %s\n", address);
}

static void destroy_state(AppState *state)
{
    if (state->audio_handle != NULL)
    {
        close_audio_device(state->audio_handle);
        state->audio_handle = NULL;
    }

    pthread_mutex_destroy(&state->audio_mutex);
    pthread_cond_destroy(&state->cond);
    pthread_mutex_destroy(&state->mutex);
}

static int install_signal_handlers(struct sigaction *old_int,
                                   struct sigaction *old_term)
{
    struct sigaction action = {0};

    action.sa_handler = handle_signal;
    sigemptyset(&action.sa_mask);

    if (sigaction(SIGINT, &action, old_int) < 0)
    {
        perror("sigaction SIGINT");
        return -1;
    }

    if (sigaction(SIGTERM, &action, old_term) < 0)
    {
        perror("sigaction SIGTERM");
        sigaction(SIGINT, old_int, NULL);
        return -1;
    }

    return 0;
}

static void restore_signal_handlers(const struct sigaction *old_int,
                                    const struct sigaction *old_term)
{
    sigaction(SIGINT, old_int, NULL);
    sigaction(SIGTERM, old_term, NULL);
}

int app_is_running(AppState *state)
{
    return atomic_load(&state->running);
}

static void app_set_mode(AppState *state, AppMode mode)
{
    pthread_mutex_lock(&state->mutex);
    atomic_store(&state->mode, mode);
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->mutex);
}

AppMode app_get_mode(AppState *state)
{
    return atomic_load(&state->mode);
}

void stop_app(AppState *state)
{    
    pthread_mutex_lock(&state->mutex);
    atomic_store(&state->running, 0);
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->mutex);
}

static void handle_search_request(AppState *state)
{
    char address[BLUETOOTH_ADDRESS_SIZE];
    snd_pcm_t *handle = NULL;

    app_set_mode(state, APP_STATE_SEARCHING);
    set_audio_device(state, NULL);

    if (state->audio_device_address[0] != '\0' &&
        bluetooth_disconnect_audio_device(state->audio_device_address) == 0)
    {
        state->audio_device_address[0] = '\0';
    }

    if (bluetooth_connect_audio_device(address, sizeof(address)) == 0)
    {
        snprintf(state->audio_device_address, sizeof(state->audio_device_address), "%s", address);

        if (open_audio_device(&handle, address) == 0)
        {
            set_audio_device(state, handle);
            app_set_mode(state, APP_STATE_RUNNING);
            return;
        }
    }

    app_set_mode(state, APP_STATE_WAITING);
}

static int wait_for_event(AppState *state)
{
    struct timespec deadline;
    int wait_result;

    pthread_mutex_lock(&state->mutex);

    while (app_is_running(state) && !signal_stop_requested && !state->search_requested)
    {
        if (clock_gettime(CLOCK_REALTIME, &deadline) < 0)
        {
            perror("clock_gettime");
            pthread_mutex_unlock(&state->mutex);
            return -1;
        }

        deadline.tv_nsec += APP_WAIT_INTERVAL_MS * 1000000L;
        if (deadline.tv_nsec >= 1000000000L)
        {
            deadline.tv_sec++;
            deadline.tv_nsec -= 1000000000L;
        }

        wait_result = pthread_cond_timedwait(&state->cond, &state->mutex, &deadline);
        if (wait_result != 0 && wait_result != ETIMEDOUT)
        {
            fprintf(stderr, "pthread_cond_timedwait: %s\n", strerror(wait_result));
            pthread_mutex_unlock(&state->mutex);
            return -1;
        }
    }

    pthread_mutex_unlock(&state->mutex);

    return 0;
}

static int run_event_loop(AppState *state)
{
    int search_requested;

    while (app_is_running(state) && !signal_stop_requested)
    {
        if (wait_for_event(state) < 0)
        {
            return -1;
        }

        pthread_mutex_lock(&state->mutex);
        search_requested = state->search_requested;
        state->search_requested = 0;
        pthread_mutex_unlock(&state->mutex);

        if (search_requested)
        {
            handle_search_request(state);
        }
    }

    return 0;
}

static int start_thread(pthread_t *thread, ThreadFunction function, AppState *state)
{
    int result = pthread_create(thread, NULL, function, state);

    if (result != 0)
    {
        fprintf(stderr, "pthread_create: %s\n", strerror(result));
        return -1;
    }

    return 0;
}

static int join_threads(pthread_t threads[], int count)
{
    int result = 0;
    int join_result;

    for (int i = 0; i < count; i++)
    {
        join_result = pthread_join(threads[i], NULL);

        if (join_result != 0)
        {
            fprintf(stderr, "pthread_join: %s\n", strerror(join_result));
            result = -1;
        }
    }

    return result;
}

static int run_threads(AppState *state)
{
    ThreadFunction functions[] = {
        sensor_thread,
        warning_thread,
        button_thread,
        led_thread
    };
    const uint8_t threads_amount = sizeof(functions) / sizeof(ThreadFunction);
    pthread_t threads[threads_amount];
    int8_t thread_count = 0;
    int result = 0;

    while (thread_count < threads_amount &&
           start_thread(&threads[thread_count], functions[thread_count], state) == 0)
    {
        thread_count++;
    }

    if ((thread_count < threads_amount) || (run_event_loop(state) < 0))
    {
        result = -1;
    }

    stop_app(state);

    if (join_threads(threads, thread_count) < 0)
    {
        result = -1;
    }

    return result;
}

int app_run(void)
{
    AppState state;
    struct sigaction old_int;
    struct sigaction old_term;
    int result;

    if (initialize_state(&state) < 0)
    {
        return -1;
    }
    signal_stop_requested = 0;
    if (install_signal_handlers(&old_int, &old_term) < 0)
    {
        destroy_state(&state);
        return -1;
    }
    initialize_audio_device(&state);
    
    result = run_threads(&state);

    restore_signal_handlers(&old_int, &old_term);
    destroy_state(&state);

    return result;
}