#define _POSIX_C_SOURCE 200809L

#include "ipc.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

static sigset_t events, input_mask;
static volatile sig_atomic_t stop_signal, child_finished, handler_error;

static void handle_signal(int number)
{
    int saved_errno = errno;
    if (number == SIGINT || number == SIGTERM) {
        stop_signal = number;
        /* SIGUSR1 пробуждает pselect, если остановка пришла перед ожиданием */
        if (kill(getpid(), SIGUSR1) == -1)
            handler_error = 1;
    } else if (number == SIGCHLD) {
        child_finished = 1;
    }
    errno = saved_errno;
}

int ipc_setup_signals(void)
{
    const int numbers[] = {SIGUSR1, SIGCHLD, SIGINT, SIGTERM};
    struct sigaction action = {0};
    action.sa_handler = handle_signal;
    action.sa_flags = SA_NOCLDSTOP;
    if (sigemptyset(&action.sa_mask) == -1 || sigemptyset(&events) == -1) {
        perror("sigemptyset");
        return -1;
    }
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); ++i) {
        if (sigaction(numbers[i], &action, NULL) == -1) {
            perror("sigaction");
            return -1;
        }
        if (i < 2 && sigaddset(&events, numbers[i]) == -1) {
            perror("sigaddset");
            return -1;
        }
    }
    if (sigprocmask(SIG_BLOCK, &events, &input_mask) == -1) {
        perror("sigprocmask");
        return -1;
    }
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); ++i) {
        if (sigdelset(&input_mask, numbers[i]) == -1) {
            perror("sigdelset");
            return -1;
        }
    }
    sigset_t stops;
    if (sigemptyset(&stops) == -1 || sigaddset(&stops, SIGINT) == -1 ||
        sigaddset(&stops, SIGTERM) == -1 ||
        sigprocmask(SIG_UNBLOCK, &stops, NULL) == -1) {
        perror("Настройка сигналов остановки");
        return -1;
    }
    return 0;
}

int ipc_interrupted(void)
{
    return stop_signal || handler_error;
}

int ipc_prepare_exec(void)
{
    /* Остановка между fork и exec остаётся ожидающей до настройки ребёнка */
    sigset_t stops;
    if (sigemptyset(&stops) == -1 || sigaddset(&stops, SIGINT) == -1 ||
        sigaddset(&stops, SIGTERM) == -1 ||
        sigprocmask(SIG_BLOCK, &stops, NULL) == -1) {
        perror("Блокировка сигналов перед exec");
        return -1;
    }
    return ipc_interrupted() ? -1 : 0;
}

int ipc_close(int fd)
{
    if (close(fd) == -1) {
        perror("close");
        return -1;
    }
    return 0;
}

int ipc_unmap(struct shared_data *data)
{
    if (munmap(data, sizeof(*data)) == -1) {
        perror("munmap");
        return -1;
    }
    return 0;
}

struct shared_data *ipc_map(int fd)
{
    struct stat info;
    if (fstat(fd, &info) == -1) {
        perror("fstat");
        return NULL;
    }
    if (info.st_size < (off_t)sizeof(struct shared_data)) {
        fprintf(stderr, "Файл обмена слишком мал\n");
        return NULL;
    }
    void *address = mmap(NULL, sizeof(struct shared_data),
                         PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (address == MAP_FAILED) {
        perror("mmap");
        return NULL;
    }
    return address;
}

int ipc_publish(struct shared_data *data, enum map_state state, pid_t peer)
{
    data->state = state;
    if (msync(data, sizeof(*data), MS_SYNC) == -1) {
        perror("msync");
        return -1;
    }
    if (kill(peer, SIGUSR1) == -1) {
        perror("kill(SIGUSR1)");
        return -1;
    }
    return 0;
}

int ipc_wait(struct shared_data *data, enum map_state unchanged,
             pid_t peer, int wait_for_parent)
{
    while (data->state == (sig_atomic_t)unchanged) {
        if (ipc_interrupted()) {
            fprintf(stderr, "[PID=%ld] Получен сигнал остановки\n", (long)getpid());
            return -1;
        }
        if ((wait_for_parent && getppid() != peer) ||
            (!wait_for_parent && child_finished)) {
            fprintf(stderr, "[PID=%ld] Второй процесс завершился\n", (long)getpid());
            return -1;
        }
        /* Блокируемся до сигнала; ребёнок раз в секунду проверяет родителя */
        struct timespec second = {1, 0};
        int result = pselect(0, NULL, NULL, NULL,
                             wait_for_parent ? &second : NULL, &input_mask);
        if (result == -1 && errno != EINTR) {
            perror("pselect ожидания");
            return -1;
        }
    }
    return ipc_interrupted() ? -1 : 0;
}

/* 1 — строка, 0 — EOF, 2 — слишком длинная строка, -1 — ошибка/остановка */
int ipc_read_line(char *line, size_t capacity, int watch_child)
{
    size_t used = 0;
    int too_long = 0;
    for (;;) {
        if (ipc_interrupted() || (watch_child && child_finished)) {
            fprintf(stderr, "Остановка ввода: сигнал или завершение ребёнка\n");
            return -1;
        }
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(STDIN_FILENO, &ready);
        int count = pselect(STDIN_FILENO + 1, &ready, NULL, NULL, NULL, &input_mask);
        if (count == -1) {
            if (errno == EINTR)
                continue;
            perror("pselect");
            return -1;
        }
        char byte;
        ssize_t length = read(STDIN_FILENO, &byte, 1);
        if (length == -1) {
            if (errno == EINTR)
                continue;
            perror("read");
            return -1;
        }
        if (length == 0 || byte == '\n') {
            line[used] = '\0';
            if (too_long)
                return 2;
            return length == 0 && used == 0 ? 0 : 1;
        }
        if (used + 1 < capacity)
            line[used++] = byte;
        else
            too_long = 1;
    }
}

int ipc_parse_number(const char *line, long long *number)
{
    char *end;
    errno = 0;
    *number = strtoll(line, &end, 10);
    int valid = end != line && errno != ERANGE;
    while (isspace((unsigned char)*end))
        ++end;
    return valid && *end == '\0';
}
