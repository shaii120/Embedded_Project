#define _DEFAULT_SOURCE

#include <stdio.h>
#include <time.h>
#include <errno.h>
#include <pthread.h>
#include <gpiod.h>

#include "app.h"
#include "config.h"
#include "button.h"

static struct gpiod_chip *chip;
static struct gpiod_line *button;
static int button_requested;

static void button_close(void)
{
    if (button_requested)
    {
        gpiod_line_release(button);
        button_requested = 0;
    }

    if (chip != NULL)
    {
        gpiod_chip_close(chip);
        chip = NULL;
    }

    button = NULL;
}

static int button_init(void)
{
    struct gpiod_line_request_config config =
    {
        .consumer = "button",
        .request_type = GPIOD_LINE_REQUEST_EVENT_BOTH_EDGES,
        .flags = GPIOD_LINE_REQUEST_FLAG_BIAS_PULL_UP
    };

    chip = gpiod_chip_open(SENSOR_CHIP);
    if (chip == NULL)
    {
        perror("gpiod_chip_open button");
        return -1;
    }

    button = gpiod_chip_get_line(chip, BUTTON_GPIO);
    if (button == NULL)
    {
        perror("gpiod_chip_get_line button");
        button_close();
        return -1;
    }

    if (gpiod_line_request(button, &config, 0) < 0)
    {
        perror("gpiod_line_request button");
        button_close();
        return -1;
    }

    button_requested = 1;

    return 0;
}

static int wait_for_button_event(void)
{
    struct timespec timeout =
    {
        .tv_sec = BUTTON_WAIT_TIMEOUT_MS / 1000,
        .tv_nsec = (BUTTON_WAIT_TIMEOUT_MS % 1000) * 1000000L
    };

    return gpiod_line_event_wait(button, &timeout);
}

static int debounce_button(void)
{
    struct timespec delay =
    {
        .tv_sec = BUTTON_DEBOUNCE_US / 1000000,
        .tv_nsec = (BUTTON_DEBOUNCE_US % 1000000) * 1000L
    };

    while (nanosleep(&delay, &delay) < 0)
    {
        if (errno != EINTR)
        {
            perror("nanosleep button");
            return -1;
        }
    }

    return gpiod_line_get_value(button);
}

static void request_search(AppState *state)
{
    pthread_mutex_lock(&state->mutex);

    if (app_is_running(state) &&
        state->mode != APP_STATE_SEARCHING &&
        !state->search_requested)
    {
        state->search_requested = 1;
        pthread_cond_broadcast(&state->cond);
    }

    pthread_mutex_unlock(&state->mutex);
}

static int handle_button_event(AppState *state, int *button_pressed)
{
    struct gpiod_line_event event;
    int result;

    if (gpiod_line_event_read(button, &event) < 0)
    {
        perror("gpiod_line_event_read");
        return -1;
    }

    if (!app_is_running(state))
    {
        return 0;
    }

    result = debounce_button();

    if (result < 0)
    {
        perror("gpiod_line_get_value button");
        return -1;
    }

    if (result != *button_pressed)
    {
        *button_pressed = result;

        if (result == SENSOR_GPIO_LOW)
        {
            request_search(state);
        }
    }

    return 0;
}

void *button_thread(void *arg)
{
    AppState *state = arg;
    int button_pressed;
    int result;

    if (button_init() < 0)
    {
        stop_app(state);
        return NULL;
    }

    button_pressed = gpiod_line_get_value(button);
    if (button_pressed < 0)
    {
        perror("gpiod_line_get_value button");
        stop_app(state);
        button_close();
        return NULL;
    }

    while (app_is_running(state))
    {
        result = wait_for_button_event();

        if ((result < 0) && (errno != EINTR))
        {
            perror("gpiod_line_event_wait");
            stop_app(state);
        }
        else if ((result > 0) && handle_button_event(state, &button_pressed) < 0)
        {
            stop_app(state);
        }
    }

    button_close();

    return NULL;
}