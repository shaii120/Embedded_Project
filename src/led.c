#include <stdio.h>
#include <time.h>
#include <errno.h>
#include <pthread.h>
#include <gpiod.h>

#include "app.h"
#include "config.h"
#include "led.h"

static struct gpiod_chip *chip;
static struct gpiod_line *led;
static int led_requested;

static void led_close(void)
{
    if (led_requested)
    {
        gpiod_line_set_value(led, 0);
        gpiod_line_release(led);
        led_requested = 0;
    }

    if (chip != NULL)
    {
        gpiod_chip_close(chip);
        chip = NULL;
    }

    led = NULL;
}

static int led_init(void)
{
    chip = gpiod_chip_open(SENSOR_CHIP);
    if (chip == NULL)
    {
        perror("gpiod_chip_open led");
        return -1;
    }

    led = gpiod_chip_get_line(chip, LED_GPIO);
    if (led == NULL)
    {
        perror("gpiod_chip_get_line led");
        led_close();
        return -1;
    }

    if (gpiod_line_request_output(led, "led", 0) < 0)
    {
        perror("gpiod_line_request_output led");
        led_close();
        return -1;
    }

    led_requested = 1;

    return 0;
}

static int set_led(int value)
{
    if (gpiod_line_set_value(led, value) < 0)
    {
        perror("gpiod_line_set_value led");
        return -1;
    }

    return 0;
}

static int wait_for_led_toggle(AppState *state)
{
    struct timespec timeout;
    int result;

    if (clock_gettime(CLOCK_REALTIME, &timeout) < 0)
    {
        perror("clock_gettime led");
        return -1;
    }
    timeout.tv_nsec += LED_BLINK_INTERVAL_MS * 1000000L;
    timeout.tv_sec += timeout.tv_nsec / 1000000000L;
    timeout.tv_nsec %= 1000000000L;

    result = pthread_cond_timedwait(&state->cond, &state->mutex, &timeout);

    if (result != 0 && result != ETIMEDOUT)
    {
        fprintf(stderr, "pthread_cond_timedwait led: %s\n", strerror(result));
        return -1;
    }

    return result == ETIMEDOUT &&
           app_is_running(state) &&
           state->mode == APP_STATE_SEARCHING;
}

static int turn_led_off(int *led_on)
{
    if (!(*led_on))
    {
        return 0;
    }
    
    if (set_led(0) < 0)
    {
        return -1;
    }

    *led_on = 0;

    return 0;
}

void *led_thread(void *arg)
{
    AppState *state = (AppState*)arg;
    int led_on = 0;
    int result = 0;

    if (led_init() < 0)
    {
        stop_app(state);
        return NULL;
    }

    pthread_mutex_lock(&state->mutex);

    while (app_is_running(state) && result == 0)
    {
        if (state->mode != APP_STATE_SEARCHING)
        {
            pthread_mutex_unlock(&state->mutex);
            result = turn_led_off(&led_on);
            pthread_mutex_lock(&state->mutex);

            if (result == 0)
            {
                result = pthread_cond_wait(&state->cond, &state->mutex);
                if (result != 0)
                {
                    fprintf(stderr, "pthread_cond_wait led: %s\n", strerror(result));
                    result = -1;
                }
            }
        }
        else
        {
            result = wait_for_led_toggle(state);
            if (result > 0)
            {
                led_on = !led_on;
                pthread_mutex_unlock(&state->mutex);
                result = set_led(led_on);
                pthread_mutex_lock(&state->mutex);
            }
        }
    }

    pthread_mutex_unlock(&state->mutex);

    led_close();

    if (result < 0)
    {
        stop_app(state);
    }

    return NULL;
}