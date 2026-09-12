#define _POSIX_C_SOURCE 200809L
#include "common.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* Родитель только проверяет ввод и пересылает числа, простоту проверяет ребёнок */
static int exchange(FILE *commands, FILE *replies, int reply_fd)
{
    if (fgetc(replies) != '1') {
        fprintf(stderr, "Ребёнок не смог открыть файл результатов\n");
        return 1;
    }
    for (;;) {
        char line[128];
        long long number;
        if (printf("[parent PID=%ld] Целое число: ", (long)getpid()) < 0 ||
            fflush(stdout) == EOF) {
            perror("Вывод приглашения");
            return 1;
        }
        int result = read_console_line(line, sizeof(line), reply_fd);
        if (result == INPUT_EOF)
            return 0;
        if (result == INPUT_ERROR) {
            perror("Ввод или канал ответа");
            return 1;
        }
        if (result == INPUT_TOO_LONG || !parse_number(line, &number)) {
            fprintf(stderr, "Нужно ввести одно целое число допустимой длины\n");
            continue;
        }
        if (fprintf(commands, "%lld\n", number) < 0 || fflush(commands) == EOF) {
            perror("Запись в канал");
            return 1;
        }
        int reply = fgetc(replies);
        if (reply == '0')
            return log_event("parent", "ребёнок завершил обработку числа", number) != 0;
        if (reply != '1') {
            fprintf(stderr, "Канал ответа закрыт или получен неверный ответ\n");
            return 1;
        }
    }
}

static int wait_for_child(pid_t pid)
{
    int status;
    pid_t result;
    do {
        result = waitpid(pid, &status, 0);
    } while (result == -1 && errno == EINTR);
    if (result == -1) {
        perror("waitpid");
        return 1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "Дочерний процесс завершился с ошибкой\n");
        return 1;
    }
    return 0;
}

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr, "Использование: %s <путь к child>\n", argv[0]);
        return 1;
    }
    char filename[4096];
    if (printf("Имя файла для результатов: ") < 0 || fflush(stdout) == EOF) {
        perror("Вывод приглашения");
        return 1;
    }
    if (read_console_line(filename, sizeof(filename), -1) != INPUT_LINE) {
        fprintf(stderr, "Не удалось прочитать имя файла допустимой длины\n");
        return 1;
    }
    filename[strcspn(filename, "\r")] = '\0';
    if (!filename[0]) {
        fprintf(stderr, "Имя файла не должно быть пустым\n");
        return 1;
    }
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        perror("signal");
        return 1;
    }
    int to_child[2], from_child[2];
    if (pipe(to_child) == -1) {
        perror("pipe");
        return 1;
    }
    if (pipe(from_child) == -1) {
        perror("pipe");
        close_fd(to_child[0]);
        close_fd(to_child[1]);
        return 1;
    }
    pid_t pid = fork();
    if (pid == -1) {
        perror("fork");
        close_fd(to_child[0]);
        close_fd(to_child[1]);
        close_fd(from_child[0]);
        close_fd(from_child[1]);
        return 1;
    }
    if (pid == 0) {
        if (close_fd(to_child[1]) || close_fd(from_child[0]))
            _exit(1);
        if (dup2(to_child[0], STDIN_FILENO) == -1 ||
            dup2(from_child[1], STDOUT_FILENO) == -1) {
            perror("dup2");
            _exit(1);
        }
        if (close_fd(to_child[0]) || close_fd(from_child[1]))
            _exit(1);
        execl(argv[1], argv[1], filename, (char *)NULL);
        perror("execl");
        _exit(1);
    }

    int failed = close_fd(to_child[0]);
    if (close_fd(from_child[1]))
        failed = 1;
    FILE *commands = fdopen(to_child[1], "w");
    FILE *replies = fdopen(from_child[0], "r");
    if (!commands || !replies) {
        perror("fdopen");
        failed = 1;
    }
    if (log_event("parent", "создан ребёнок PID", (long long)pid) != 0)
        failed = 1;
    if (!failed)
        failed = exchange(commands, replies, from_child[0]);

    /* EOF в первом канале позволяет ребёнку завершиться и при конце ввода */
    if (commands) {
        if (fclose(commands) == EOF) { perror("fclose"); failed = 1; }
    } else if (close_fd(to_child[1])) {
        failed = 1;
    }
    if (replies) {
        if (fclose(replies) == EOF) { perror("fclose"); failed = 1; }
    } else if (close_fd(from_child[0])) {
        failed = 1;
    }
    if (wait_for_child(pid))
        failed = 1;
    return failed;
}
