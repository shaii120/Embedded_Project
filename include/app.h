#ifndef APP_H
#define APP_H

#include <pthread.h>
#include <stdatomic.h>

typedef struct
{
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    atomic_bool running;

    double distance;
    int distance_valid;
} AppState;

int app_run(void);

void stop_app(AppState *);

#endif