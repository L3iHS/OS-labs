#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "batcher_sort.h"
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

struct shared {
    int *array;
    size_t length, threads, ready, arrived, generation;
    int start;
    pthread_mutex_t mutex;
    pthread_cond_t condition;
};

struct worker {
    struct shared *shared;
    size_t index;
};

static void check_output(int result)
{
    if (result < 0 || fflush(stderr) == EOF)
        exit(EXIT_FAILURE);
}

/* Неожиданная ошибка синхронизации не должна оставлять другие потоки в ожидании */
static void check_thread(int code, const char *operation)
{
    if (code) {
        check_output(fprintf(stderr, "%s: %s\n", operation, strerror(code)));
        exit(EXIT_FAILURE);
    }
}

static void print_thread(size_t index)
{
    uint64_t tid;
#ifdef __APPLE__
    check_thread(pthread_threadid_np(NULL, &tid), "pthread_threadid_np");
#elif defined(__linux__)
    long value = syscall(SYS_gettid);
    if (value == -1) { perror("gettid"); exit(EXIT_FAILURE); }
    tid = (uint64_t)value;
#else
#error Нужна macOS или Linux
#endif
    check_output(fprintf(stderr, "PID=%ld TID=%" PRIu64 " участник=%zu\n",
            (long)getpid(), tid, index));
}

/* Повторно используемый барьер: поколение защищает от ложных пробуждений */
static void barrier(struct shared *s)
{
    if (s->threads == 1)
        return;
    check_thread(pthread_mutex_lock(&s->mutex), "pthread_mutex_lock");
    size_t generation = s->generation;
    if (++s->arrived == s->threads) {
        s->arrived = 0;
        ++s->generation;
        check_thread(pthread_cond_broadcast(&s->condition), "pthread_cond_broadcast");
    } else {
        while (generation == s->generation)
            check_thread(pthread_cond_wait(&s->condition, &s->mutex), "pthread_cond_wait");
    }
    check_thread(pthread_mutex_unlock(&s->mutex), "pthread_mutex_unlock");
}

/* Слои чётно-нечётной сети слияния Бетчера, а не обмены соседних элементов */
static void sort_layers(struct worker *worker)
{
    struct shared *s = worker->shared;
    for (size_t half = 1; half < s->length; half *= 2) {
        for (size_t step = half; step; step /= 2) {
            /* В одном слое пары не пересекаются, поэтому mutex для массива не нужен */
            for (size_t pair = worker->index; pair < s->length / 2; pair += s->threads) {
                size_t left = step % half + (pair / step) * (2 * step) + pair % step;
                size_t right = left + step;
                if (right < s->length && left / (2 * half) == right / (2 * half)
                    && s->array[left] > s->array[right]) {
                    int temporary = s->array[left];
                    s->array[left] = s->array[right];
                    s->array[right] = temporary;
                }
            }
            barrier(s);
        }
    }
}

static void *worker_main(void *argument)
{
    struct worker *worker = argument;
    struct shared *s = worker->shared;
    print_thread(worker->index);
    check_thread(pthread_mutex_lock(&s->mutex), "pthread_mutex_lock");
    ++s->ready;
    check_thread(pthread_cond_broadcast(&s->condition), "pthread_cond_broadcast");
    while (!s->start)
        check_thread(pthread_cond_wait(&s->condition, &s->mutex), "pthread_cond_wait");
    int run = s->start > 0;
    check_thread(pthread_mutex_unlock(&s->mutex), "pthread_mutex_unlock");
    if (run)
        sort_layers(worker);
    return NULL;
}

int batcher_sort(int *values, size_t count, size_t thread_limit,
                 unsigned pause_seconds, struct sort_result *result)
{
    if (!thread_limit || !result || (count && !values)) {
        check_output(fprintf(stderr, "Неверные параметры сортировки\n"));
        return 1;
    }
    size_t length = 1;
    while (length < count) {
        if (length > SIZE_MAX / 2) {
            check_output(fprintf(stderr, "Слишком большой массив\n"));
            return 1;
        }
        length *= 2;
    }
    if (length > SIZE_MAX / sizeof(int)) {
        check_output(fprintf(stderr, "Размер массива превышает допустимый\n"));
        return 1;
    }
    size_t threads = length < 2 ? 1 : length / 2;
    if (threads > thread_limit)
        threads = thread_limit;
    struct shared s = {.length = length, .threads = threads};
    s.array = malloc(length * sizeof(*s.array));
    if (!s.array) { perror("malloc"); return 1; }
    if (count)
        memcpy(s.array, values, count * sizeof(*values));
    for (size_t i = count; i < length; ++i)
        s.array[i] = INT_MAX;
    if (threads > SIZE_MAX / sizeof(struct worker) || threads > SIZE_MAX / sizeof(pthread_t)) {
        check_output(fprintf(stderr, "Слишком много потоков\n"));
        free(s.array);
        return 1;
    }
    struct worker *workers = calloc(threads, sizeof(*workers));
    pthread_t *ids = calloc(threads, sizeof(*ids));
    if (!workers || !ids) {
        perror("calloc"); free(ids); free(workers); free(s.array); return 1;
    }
    int error = pthread_mutex_init(&s.mutex, NULL);
    if (error) {
        check_output(fprintf(stderr, "pthread_mutex_init: %s\n", strerror(error)));
        free(ids); free(workers); free(s.array); return 1;
    }
    error = pthread_cond_init(&s.condition, NULL);
    if (error) {
        check_output(fprintf(stderr, "pthread_cond_init: %s\n", strerror(error)));
        check_thread(pthread_mutex_destroy(&s.mutex), "pthread_mutex_destroy");
        free(ids); free(workers); free(s.array); return 1;
    }

    size_t created = 0;
    int failed = 0;
    for (size_t i = 0; i < threads; ++i) {
        workers[i] = (struct worker){&s, i};
        if (!i)
            continue;
        error = pthread_create(&ids[i], NULL, worker_main, &workers[i]);
        if (error) {
            check_output(fprintf(stderr, "pthread_create: %s\n", strerror(error)));
            failed = 1;
            break;
        }
        ++created;
    }
    print_thread(0);
    check_output(fprintf(stderr, "Лимит потоков=%zu используется=%zu\n", thread_limit, threads));
    check_thread(pthread_mutex_lock(&s.mutex), "pthread_mutex_lock");
    while (!failed && s.ready != created)
        check_thread(pthread_cond_wait(&s.condition, &s.mutex), "pthread_cond_wait");
    check_thread(pthread_mutex_unlock(&s.mutex), "pthread_mutex_unlock");
    if (!failed && pause_seconds) {
        check_output(fprintf(stderr, "Пауза для наблюдения: %u с\n", pause_seconds));
        while (pause_seconds)
            pause_seconds = sleep(pause_seconds);
    }

    struct timespec begin = {0}, end = {0};
    if (!failed && clock_gettime(CLOCK_MONOTONIC, &begin) == -1) {
        perror("clock_gettime"); failed = 1;
    }
    check_thread(pthread_mutex_lock(&s.mutex), "pthread_mutex_lock");
    /* При частичном запуске потоки получают ABORT до входа в барьер */
    s.start = failed ? -1 : 1;
    check_thread(pthread_cond_broadcast(&s.condition), "pthread_cond_broadcast");
    check_thread(pthread_mutex_unlock(&s.mutex), "pthread_mutex_unlock");
    if (!failed) {
        sort_layers(&workers[0]);
        if (clock_gettime(CLOCK_MONOTONIC, &end) == -1) {
            perror("clock_gettime"); failed = 1;
        }
    }
    for (size_t i = 1; i <= created; ++i)
        check_thread(pthread_join(ids[i], NULL), "pthread_join");
    check_thread(pthread_cond_destroy(&s.condition), "pthread_cond_destroy");
    check_thread(pthread_mutex_destroy(&s.mutex), "pthread_mutex_destroy");
    if (!failed) {
        if (count)
            memcpy(values, s.array, count * sizeof(*values));
        result->threads = threads;
        result->seconds = (double)(end.tv_sec - begin.tv_sec)
                        + (double)(end.tv_nsec - begin.tv_nsec) / 1000000000.0;
    }
    free(ids);
    free(workers);
    free(s.array);
    return failed;
}
