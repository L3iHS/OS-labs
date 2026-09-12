#define _POSIX_C_SOURCE 200809L
#include "common.h"

#include <ctype.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int close_fd(int fd)
{
    if (close(fd) == -1) {
        perror("close");
        return 1;
    }
    return 0;
}

int parse_number(const char *line, long long *number)
{
    char *end;
    errno = 0;
    long long value = strtoll(line, &end, 10);
    int valid = end != line && errno != ERANGE;
    while (isspace((unsigned char)*end))
        ++end;
    if (!valid || *end != '\0')
        return 0;
    *number = value;
    return 1;
}

int log_event(const char *role, const char *message, long long value)
{
    if (fprintf(stderr, "[%s PID=%ld] %s: %lld\n",
                role, (long)getpid(), message, value) < 0) {
        perror("Вывод сообщения");
        return 1;
    }
    return 0;
}

/* poll замечает закрытие канала ребёнка, даже когда пользователь ещё вводит строку */
int read_console_line(char *buffer, size_t capacity, int peer_fd)
{
    size_t used = 0;
    int too_long = 0;
    if (capacity < 2) { errno = EINVAL; return INPUT_ERROR; }
    for (;;) {
        struct pollfd fds[2] = {
            {STDIN_FILENO, POLLIN, 0}, {peer_fd, POLLIN, 0}
        };
        int ready = poll(fds, peer_fd < 0 ? 1 : 2, -1);
        if (ready == -1) {
            if (errno == EINTR)
                continue;
            return INPUT_ERROR;
        }
        if (peer_fd >= 0 && fds[1].revents) {
            errno = EPIPE;
            return INPUT_ERROR;
        }
        if (fds[0].revents & POLLNVAL) {
            errno = EBADF;
            return INPUT_ERROR;
        }
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            char byte;
            ssize_t count = read(STDIN_FILENO, &byte, 1);
            if (count == -1) {
                if (errno == EINTR)
                    continue;
                return INPUT_ERROR;
            }
            if (count == 0 || byte == '\n') {
                buffer[used] = '\0';
                if (too_long)
                    return INPUT_TOO_LONG;
                return count == 0 && used == 0 ? INPUT_EOF : INPUT_LINE;
            }
            if (used + 1 < capacity)
                buffer[used++] = byte;
            else
                too_long = 1;
        }
    }
}
