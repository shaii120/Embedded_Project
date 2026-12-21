// #define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>

#include "app.h"
#include "config.h"
#include "sensor.h"
#include "warning.h"

#define APP_WAIT_INTERVAL_MS 100

static volatile sig_atomic_t stop_requested;

static void handle_signal(int signal)
{
    (void)signal;
    stop_requested = 1;
}

static int initialize_state(AppState *state)
{
    atomic_init(&state->running, 1);
    state->distance = SENSOR_INVALID_DISTANCE;
    state->distance_valid = 0;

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

    return 0;
}

static void destroy_state(AppState *state)
{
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

static void stop_app(AppState *state)
{
    pthread_mutex_lock(&state->mutex);
    state->running = 0;
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->mutex);
}

static int wait_for_shutdown(AppState *state)
{
    struct timespec deadline;
    int result = 0;
    int wait_result;

    pthread_mutex_lock(&state->mutex);

    while (state->running && !stop_requested && result == 0)
    {
        if (clock_gettime(CLOCK_REALTIME, &deadline) < 0)
        {
            perror("clock_gettime");
            result = -1;
        }
        else
        {
            deadline.tv_nsec += APP_WAIT_INTERVAL_MS * 1000000L;

            if (deadline.tv_nsec >= 1000000000L)
            {
                deadline.tv_sec++;
                deadline.tv_nsec -= 1000000000L;
            }

            wait_result = pthread_cond_timedwait(&state->cond, &state->mutex,&deadline);

            if (wait_result != 0 && wait_result != ETIMEDOUT)
            {
                fprintf(stderr, "pthread_cond_timedwait: %s\n", strerror(wait_result));
                result = -1;
            }
        }
    }

    pthread_mutex_unlock(&state->mutex);

    return result;
}

static int join_thread(pthread_t thread)
{
    int result = pthread_join(thread, NULL);

    if (result != 0)
    {
        fprintf(stderr, "pthread_join: %s\n", strerror(result));
        return -1;
    }

    return 0;
}

static int run_threads(AppState *state)
{
    pthread_t sensor_tid;
    pthread_t warning_tid;
    int result;

    result = pthread_create(&sensor_tid, NULL, sensor_thread, state);

    if (result != 0)
    {
        fprintf(stderr, "pthread_create sensor: %s\n", strerror(result));
        return -1;
    }

    result = pthread_create(&warning_tid, NULL, warning_thread, state);

    if (result != 0)
    {
        fprintf(stderr, "pthread_create warning: %s\n", strerror(result));

        stop_app(state);

        return join_thread(sensor_tid);
    }

    result = wait_for_shutdown(state);

    stop_app(state);

    if (join_thread(sensor_tid) < 0)
    {
        result = -1;
    }

    if (join_thread(warning_tid) < 0)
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

    stop_requested = 0;

    if (install_signal_handlers(&old_int, &old_term) < 0)
    {
        destroy_state(&state);
        return -1;
    }

    result = run_threads(&state);

    restore_signal_handlers(&old_int, &old_term);
    destroy_state(&state);

    return result;
}