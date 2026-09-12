#ifndef LAB2_COMMON_H
#define LAB2_COMMON_H

#include <errno.h>
#include <stddef.h>

enum input_result { INPUT_ERROR = -1, INPUT_EOF = 0, INPUT_LINE = 1, INPUT_TOO_LONG = 2 };

int close_fd(int fd);
int read_console_line(char *buffer, size_t capacity, int peer_fd);
int parse_number(const char *line, long long *number);
int log_event(const char *role, const char *message, long long value);

#endif
