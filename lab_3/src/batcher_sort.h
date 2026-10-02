#ifndef BATCHER_SORT_H
#define BATCHER_SORT_H

#include <stddef.h>

struct sort_result {
    size_t threads;
    double seconds;
};

int batcher_sort(int *values, size_t count, size_t thread_limit,
                 unsigned pause_seconds, struct sort_result *result);

#endif
