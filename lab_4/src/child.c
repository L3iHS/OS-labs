#define _POSIX_C_SOURCE 200809L

#include "ipc.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int is_prime(long long number, pid_t parent)
{
    if (number < 2)
        return 0;
    for (long long divisor = 2; divisor <= number / divisor; ++divisor) {
        if (ipc_interrupted() || ((divisor % 1024 == 0) && getppid() != parent))
            return -1;
        if (number % divisor == 0)
            return 0;
    }
    return 1;
}

/* 0 — запрос завершения от родителя, 1 — ошибка, 2 — простое/отрицательное */
static int process_numbers(struct shared_data *data, FILE *file, pid_t parent)
{
    if (ipc_publish(data, MAP_READY, parent) == -1)
        return 1;
    enum map_state previous = MAP_READY;
    while (!ipc_interrupted()) {
        if (ipc_wait(data, previous, parent, 1) == -1)
            return 1;
        if (data->state == MAP_STOP)
            return 0;
        if (data->state != MAP_REQUEST) {
            fprintf(stderr, "Неверное состояние файла обмена\n");
            return 1;
        }
        long long number = data->number;
        int prime = number >= 0 ? is_prime(number, parent) : 0;
        if (prime == -1)
            return 1;
        if (number < 0 || prime)
            return 2;
        enum map_state reply = MAP_SKIPPED;
        if (number < 2) {
            if (fprintf(stderr, "[child PID=%ld] 0 и 1 пропускаются\n",
                        (long)getpid()) < 0)
                return 1;
        } else {
            if (fprintf(file, "%lld\n", number) < 0 || fflush(file) == EOF) {
                perror("Запись результата");
                return 1;
            }
            reply = MAP_SAVED;
            if (fprintf(stderr, "[child PID=%ld] Составное число %lld записано\n",
                        (long)getpid(), number) < 0)
                return 1;
        }
        if (ipc_publish(data, reply, parent) == -1)
            return 1;
        previous = reply;
    }
    return 1;
}

int main(int argc, char *argv[])
{
    long long fd_number, parent_number;
    if (argc != 4 || !ipc_parse_number(argv[1], &fd_number) ||
        !ipc_parse_number(argv[2], &parent_number) ||
        fd_number < 0 || fd_number > INT_MAX ||
        parent_number <= 0 || parent_number > INT_MAX) {
        fprintf(stderr, "Использование: child <fd обмена> <PID родителя> <файл>\n");
        return 1;
    }
    int fd = (int)fd_number;
    pid_t parent = (pid_t)parent_number;
    if (ipc_setup_signals() == -1 || ipc_interrupted()) {
        ipc_close(fd);
        return 1;
    }
    struct shared_data *data = ipc_map(fd);
    int failed = data == NULL;
    if (ipc_close(fd) == -1)
        failed = 1;
    FILE *file = NULL;
    int finish = 1;
    if (!failed) {
        file = fopen(argv[3], "w");
        if (!file) {
            perror("Открытие файла результатов");
            failed = 1;
        } else if (fprintf(stderr, "[child PID=%ld] parent PID=%ld, файл %s\n",
                           (long)getpid(), (long)parent, argv[3]) < 0) {
            failed = 1;
        } else {
            finish = process_numbers(data, file, parent);
            failed = finish == 1;
        }
    }
    if (file && fclose(file) == EOF) {
        perror("Закрытие файла результатов");
        failed = 1;
    }
    if (data) {
        if (!failed && finish == 2 && ipc_publish(data, MAP_STOP, parent) == -1)
            failed = 1;
        if (failed && getppid() == parent &&
            ipc_publish(data, MAP_ERROR, parent) == -1)
            failed = 1;
        if (ipc_unmap(data) == -1)
            failed = 1;
    }
    return failed;
}
