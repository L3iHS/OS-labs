#include "commands.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char delimiters[] = " \t\r\n\v\f";

static int parse_float(const char *token, float *value)
{
    if (token == NULL) {
        return 0;
    }
    char *end;
    errno = 0;
    *value = strtof(token, &end);
    return errno == 0 && end != token && *end == '\0' && isfinite(*value);
}

static int parse_positive_int(const char *token, int *value)
{
    if (token == NULL) {
        return 0;
    }
    char *end;
    errno = 0;
    const long parsed = strtol(token, &end, 10);
    if (errno != 0 || end == token || *end != '\0' || parsed < 1 || parsed > INT_MAX) {
        return 0;
    }
    *value = (int)parsed;
    return 1;
}

int run_commands(struct contracts *api, SwitchFunc switch_library, void *data)
{
    char *line = NULL;
    size_t capacity = 0;
    while (getline(&line, &capacity, stdin) >= 0) {
        char *state;
        const char *command = strtok_r(line, delimiters, &state);
        if (command == NULL) {
            continue;
        }
        if (strcmp(command, "0") == 0 && strtok_r(NULL, delimiters, &state) == NULL) {
            if (switch_library != NULL) {
                switch_library(api, data);
            } else {
                puts("Error: library switching is unavailable");
            }
        } else if (strcmp(command, "1") == 0) {
            float a, b, step;
            if (!parse_float(strtok_r(NULL, delimiters, &state), &a) ||
                !parse_float(strtok_r(NULL, delimiters, &state), &b) ||
                !parse_float(strtok_r(NULL, delimiters, &state), &step) ||
                strtok_r(NULL, delimiters, &state) != NULL || a > b || step <= 0) {
                puts("Error: expected 1 A B e with A <= B and e > 0");
                continue;
            }
            const float result = api->integral(a, b, step);
            if (isfinite(result)) {
                printf("%.9g\n", (double)result);
            } else {
                puts("Error: integration cannot be represented with these arguments");
            }
        } else if (strcmp(command, "2") == 0) {
            int x;
            if (!parse_positive_int(strtok_r(NULL, delimiters, &state), &x) ||
                strtok_r(NULL, delimiters, &state) != NULL) {
                puts("Error: expected 2 x with a positive integer x");
                continue;
            }
            printf("%.9g\n", (double)api->exp(x));
        } else {
            puts("Error: unknown command");
        }
    }

    const int result = feof(stdin) ? EXIT_SUCCESS : EXIT_FAILURE;
    if (result == EXIT_FAILURE) {
        perror("getline");
    }
    free(line);
    return result;
}
