#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define EVENT_COUNT 5

typedef struct {
    int  id;
    char text[64];
} Event;

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t  condition;
    bool  ready;
    bool  stopping;
    void *data;
} Monitor;

static Monitor mon = {
    .mutex     = PTHREAD_MUTEX_INITIALIZER,
    .condition = PTHREAD_COND_INITIALIZER
};

static void check(int rc, const char *what)
{
    if (rc != 0) {
        fprintf(stderr, "%s: %s\n", what, strerror(rc));
        exit(EXIT_FAILURE);
    }
}

static void delay_1s(void)
{
    struct timespec t = {1, 0};
    while (nanosleep(&t, &t) == -1) {
        if (errno != EINTR) {
            fprintf(stderr, "nanosleep: %s\n", strerror(errno));
            break;
        }
    }
}

static void stop_monitor(void)
{
    pthread_mutex_lock(&mon.mutex);
    mon.stopping = true;
    pthread_cond_broadcast(&mon.condition);
    pthread_mutex_unlock(&mon.mutex);
}

static void *producer(void *arg)
{
    (void)arg;

    for (int i = 1; i <= EVENT_COUNT; i++) {
        delay_1s();
        Event *e = malloc(sizeof *e);
        if (e == NULL) {
            fprintf(stderr, "Не удалось выделить память под событие %d\n", i);
            break;
        }
        e->id = i;
        snprintf(e->text, sizeof e->text, "данные #%d", i);

        pthread_mutex_lock(&mon.mutex);
        while (mon.ready && !mon.stopping)
            pthread_cond_wait(&mon.condition, &mon.mutex);
        mon.data  = e;
        mon.ready = true;
        printf("[Поставщик] событие %d отправлено (%s, адрес %p)\n",
               e->id, e->text, (void *)e);
        pthread_cond_broadcast(&mon.condition);
        pthread_mutex_unlock(&mon.mutex);
    }

    stop_monitor();
    return NULL;
}

static void *consumer(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&mon.mutex);
        while (!mon.ready && !mon.stopping)
            pthread_cond_wait(&mon.condition, &mon.mutex);

        if (!mon.ready && mon.stopping) {
            pthread_mutex_unlock(&mon.mutex);
            break;
        }
        Event *e = mon.data;
        mon.data  = NULL;
        mon.ready = false;
        printf("[Потребитель] событие %d обработано (%s, адрес %p)\n",
               e->id, e->text, (void *)e);
        pthread_cond_broadcast(&mon.condition);
        pthread_mutex_unlock(&mon.mutex);
        free(e);
    }
    return NULL;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    pthread_t prod, cons;
    check(pthread_create(&cons, NULL, consumer, NULL), "pthread_create consumer");
    int rc = pthread_create(&prod, NULL, producer, NULL);
    if (rc != 0) {
        stop_monitor();
        pthread_join(cons, NULL);
        check(rc, "pthread_create producer");
    }
    check(pthread_join(prod, NULL), "pthread_join producer");
    check(pthread_join(cons, NULL), "pthread_join consumer");
    check(pthread_cond_destroy(&mon.condition), "pthread_cond_destroy");
    check(pthread_mutex_destroy(&mon.mutex), "pthread_mutex_destroy");
    return EXIT_SUCCESS;
}