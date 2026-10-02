#define _POSIX_C_SOURCE 200809L

#include "batcher_sort.h"
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_size(const char *text, size_t *value)
{
    char *end;
    errno = 0;
    uintmax_t number = strtoumax(text, &end, 10);
    if (*text < '0' || *text > '9' || *end || errno == ERANGE || number > SIZE_MAX)
        return 1;
    *value = (size_t)number;
    return 0;
}

static int read_token(char *token, size_t capacity)
{
    int c;
    do {
        c = getchar();
    } while (c != EOF && isspace((unsigned char)c));
    if (c == EOF) {
        if (ferror(stdin)) perror("Чтение ввода");
        else fprintf(stderr, "Недостаточно входных данных\n");
        return 1;
    }
    size_t length = 0;
    int too_long = 0;
    do {
        if (length + 1 < capacity) token[length++] = (char)c;
        else too_long = 1;
        c = getchar();
    } while (c != EOF && !isspace((unsigned char)c));
    token[length] = '\0';
    if (too_long || ferror(stdin)) {
        fprintf(stderr, "Ошибка чтения числа или слишком длинная запись\n");
        return 1;
    }
    return 0;
}

int main(int argc, char *argv[])
{
    size_t limit = 0, pause = 0;
    for (int i = 1; i < argc; i += 2) {
        if (i + 1 == argc) {
            fprintf(stderr, "После ключа требуется значение\n");
            return 1;
        }
        if (!strcmp(argv[i], "--threads")) {
            if (parse_size(argv[i + 1], &limit) || !limit) {
                fprintf(stderr, "Количество потоков должно быть положительным\n");
                return 1;
            }
        } else if (!strcmp(argv[i], "--pause")) {
            if (parse_size(argv[i + 1], &pause) || pause > UINT_MAX) {
                fprintf(stderr, "Неверная длительность паузы\n");
                return 1;
            }
        } else {
            fprintf(stderr, "Неизвестный ключ: %s\n", argv[i]);
            return 1;
        }
    }
    if (!limit) {
        fprintf(stderr, "Использование: %s --threads N [--pause секунды]\n", argv[0]);
        return 1;
    }
    char token[128];
    size_t count;
    if (read_token(token, sizeof(token)) || parse_size(token, &count)
        || count > SIZE_MAX / sizeof(int)) {
        fprintf(stderr, "Неверное количество элементов\n");
        return 1;
    }
    int *values = count ? malloc(count * sizeof(*values)) : NULL;
    if (count && !values) { perror("malloc"); return 1; }
    for (size_t i = 0; i < count; ++i) {
        if (read_token(token, sizeof(token))) { free(values); return 1; }
        char *end;
        errno = 0;
        intmax_t value = strtoimax(token, &end, 10);
        if (!*token || *end || errno == ERANGE || value < INT_MIN || value > INT_MAX) {
            fprintf(stderr, "Элемент %zu не является числом типа int\n", i);
            free(values);
            return 1;
        }
        values[i] = (int)value;
    }
    int c;
    while ((c = getchar()) != EOF) {
        if (!isspace((unsigned char)c)) {
            fprintf(stderr, "После массива остались лишние данные\n");
            free(values);
            return 1;
        }
    }
    if (ferror(stdin)) { perror("Чтение ввода"); free(values); return 1; }
    struct sort_result result;
    if (batcher_sort(values, count, limit, (unsigned)pause, &result)) {
        free(values);
        return 1;
    }
    for (size_t i = 0; i < count; ++i) {
        if (printf("%s%d", i ? " " : "", values[i]) < 0) {
            perror("Вывод массива"); free(values); return 1;
        }
    }
    if (putchar('\n') == EOF || fflush(stdout) == EOF) {
        perror("Вывод массива"); free(values); return 1;
    }
    if (fprintf(stderr, "Элементов=%zu потоков=%zu время_с=%.9f\n",
                count, result.threads, result.seconds) < 0) {
        perror("Вывод времени"); free(values); return 1;
    }
    free(values);
    return 0;
}
