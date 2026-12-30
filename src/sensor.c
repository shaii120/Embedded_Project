#define _DEFAULT_SOURCE

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <gpiod.h>

#include "app.h"
#include "config.h"
#include "sensor.h"

static struct gpiod_chip *chip;
static struct gpiod_line *trig;
static struct gpiod_line *echo;

static int trig_requested;
static int echo_requested;

static void gpio_close(void)
{
    if (trig_requested)
    {
        gpiod_line_release(trig);
        trig_requested = 0;
    }

    if (echo_requested)
    {
        gpiod_line_release(echo);
        echo_requested = 0;
    }

    if (chip != NULL)
    {
        gpiod_chip_close(chip);
        chip = NULL;
    }

    trig = NULL;
    echo = NULL;
}

static int gpio_init(void)
{
    chip = gpiod_chip_open(SENSOR_CHIP);

    if (chip == NULL)
    {
        perror("gpiod_chip_open");
        return -1;
    }

    trig = gpiod_chip_get_line(chip, SENSOR_TRIG_GPIO);
    echo = gpiod_chip_get_line(chip, SENSOR_ECHO_GPIO);

    if (trig == NULL || echo == NULL)
    {
        perror("gpiod_chip_get_line");
        gpio_close();
        return -1;
    }

    if (gpiod_line_request_output(trig, "sensor", SENSOR_GPIO_LOW) < 0)
    {
        perror("gpiod_line_request_output");
        gpio_close();
        return -1;
    }

    trig_requested = 1;

    if (gpiod_line_request_input(echo, "sensor") < 0)
    {
        perror("gpiod_line_request_input");
        gpio_close();
        return -1;
    }

    echo_requested = 1;

    return 0;
}

static int set_trig(int value)
{
    return gpiod_line_set_value(trig, value);
}

static int get_echo(void)
{
    return gpiod_line_get_value(echo);
}

static int now_ns(long long *timestamp)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
    {
        return -1;
    }

    *timestamp = (long long)ts.tv_sec * NANOSECONDS_PER_SECOND + ts.tv_nsec;

    return 0;
}

static int wait_for_echo_level(int level)
{
    long long start;
    long long current;
    int value;

    if (now_ns(&start) < 0)
    {
        return -1;
    }

    value = get_echo();

    while (value != level)
    {
        if (value < 0 || now_ns(&current) < 0)
        {
            return -1;
        }

        if (current - start > SENSOR_TIMEOUT_NS)
        {
            return -1;
        }

        value = get_echo();
    }

    return 0;
}

static int trigger_sensor(void)
{
    if (set_trig(SENSOR_GPIO_HIGH) < 0)
    {
        return -1;
    }

    usleep(SENSOR_TRIGGER_HIGH_US);
    
    return set_trig(SENSOR_GPIO_LOW);
}

static double measure_distance(void)
{
    long long start;
    long long end;
    
    if (trigger_sensor() < 0 ||
        wait_for_echo_level(SENSOR_GPIO_HIGH) < 0 ||
        now_ns(&start) < 0 ||
        wait_for_echo_level(SENSOR_GPIO_LOW) < 0 ||
        now_ns(&end) < 0)
    {
        return SENSOR_INVALID_DISTANCE;
    }

    return (double)(end - start) / NANOSECONDS_PER_SECOND *
           SENSOR_SPEED_OF_SOUND_CM_PER_SEC / SENSOR_ROUND_TRIP_DIVISOR;
}

static void update_distance(AppState *state, double distance)
{
    int was_alert_distance;
    int has_alert_distance;

    pthread_mutex_lock(&state->mutex);

    was_alert_distance = state->distance_valid &&
                         state->distance <= ALERT_MAX_DISTANCE;

    state->distance_valid =
        distance >= SENSOR_MIN_DISTANCE &&
        distance <= SENSOR_MAX_DISTANCE;

    state->distance = state->distance_valid ? distance : SENSOR_INVALID_DISTANCE;

    has_alert_distance = state->distance_valid &&
                         state->distance <= ALERT_MAX_DISTANCE;

    if (!was_alert_distance && has_alert_distance)
    {
        pthread_cond_broadcast(&state->cond);
    }

    pthread_mutex_unlock(&state->mutex);
}

static int wait_for_running(AppState *state)
{
    int result;

    pthread_mutex_lock(&state->mutex);

    while (app_is_running(state) && app_get_mode(state) != APP_STATE_RUNNING)
    {
        result = pthread_cond_wait(&state->cond, &state->mutex);

        if (result != 0)
        {
            fprintf(stderr, "pthread_cond_wait: %s\n", strerror(result));
            pthread_mutex_unlock(&state->mutex);
            return -1;
        }
    }

    result = app_is_running(state);

    pthread_mutex_unlock(&state->mutex);

    return result;
}

void *sensor_thread(void *arg)
{
    AppState *state = arg;

    if (gpio_init() < 0)
    {
        stop_app(state);
        return NULL;
    }

    usleep(SENSOR_STARTUP_DELAY_US);


    while (app_is_running(state))
    {
        update_distance(state, measure_distance());
        usleep(SENSOR_INTERVAL_US);

        if ((app_get_mode(state) != APP_STATE_RUNNING) && wait_for_running(state) < 0)
        {
            stop_app(state);
        }
    }

    gpio_close();

    return NULL;
}