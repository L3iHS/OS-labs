#define _POSIX_C_SOURCE 200809L

#include "ipc.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static int create_exchange(int *descriptor, struct shared_data **data)
{
    char name[] = "/tmp/os-lab4-XXXXXX";
    int fd = mkstemp(name);
    if (fd == -1) {
        perror("mkstemp");
        return -1;
    }
    int failed = 0;
    /* После unlink файл живёт, пока остаются fd или отображения */
    if (unlink(name) == -1) {
        perror("unlink файла обмена");
        failed = 1;
    }
    if (!failed && ftruncate(fd, sizeof(**data)) == -1) {
        perror("ftruncate");
        failed = 1;
    }
    if (!failed) {
        *data = ipc_map(fd);
        failed = *data == NULL;
    }
    if (failed) {
        ipc_close(fd);
        if (unlink(name) == -1 && errno != ENOENT)
            perror("Очистка файла обмена");
        return -1;
    }
    (*data)->state = MAP_INITIAL;
    (*data)->number = 0;
    *descriptor = fd;
    return 0;
}

static int exchange_numbers(struct shared_data *data, pid_t child)
{
    char line[128];
    if (ipc_wait(data, MAP_INITIAL, child, 0) == -1 || data->state != MAP_READY) {
        fprintf(stderr, "Ребёнок не смог начать работу\n");
        return 1;
    }
    for (;;) {
        if (printf("Целое число: ") < 0 || fflush(stdout) == EOF) {
            perror("Вывод приглашения");
            return 1;
        }
        int input = ipc_read_line(line, sizeof(line), 1);
        if (input == 0)
            return ipc_publish(data, MAP_STOP, child) == -1;
        if (input == -1)
            return 1;
        if (input == 2 || !ipc_parse_number(line, &data->number)) {
            fprintf(stderr, "Нужно ввести одно целое число\n");
            continue;
        }
        if (ipc_publish(data, MAP_REQUEST, child) == -1 ||
            ipc_wait(data, MAP_REQUEST, child, 0) == -1)
            return 1;
        if (data->state == MAP_STOP)
            return 0;
        if (data->state != MAP_SAVED && data->state != MAP_SKIPPED) {
            fprintf(stderr, "Ребёнок сообщил об ошибке\n");
            return 1;
        }
    }
}

static int finish_child(pid_t child, int stop)
{
    int failed = 0;
    if (stop && kill(child, SIGTERM) == -1 && errno != ESRCH) {
        perror("kill(SIGTERM)");
        failed = 1;
    }
    int status;
    pid_t result;
    do {
        result = waitpid(child, &status, 0);
    } while (result == -1 && errno == EINTR);
    if (result == -1) {
        perror("waitpid");
        return 1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "Дочерний процесс завершился с ошибкой\n");
        failed = 1;
    }
    return failed;
}

int main(int argc, char *argv[])
{
    if (argc > 2) {
        fprintf(stderr, "Использование: %s [путь к child]\n", argv[0]);
        return 1;
    }
    const char *child_path = argc == 2 ? argv[1] : "./build/child";
    char filename[512], fd_text[32], pid_text[32];
    if (ipc_setup_signals() == -1)
        return 1;
    if (printf("Имя файла для результатов: ") < 0 || fflush(stdout) == EOF) {
        perror("Вывод приглашения");
        return 1;
    }
    if (ipc_read_line(filename, sizeof(filename), 0) != 1 || filename[0] == '\0') {
        fprintf(stderr, "Не удалось получить допустимое имя файла\n");
        return 1;
    }

    int fd;
    struct shared_data *data = NULL;
    if (create_exchange(&fd, &data) == -1)
        return 1;
    int fd_length = snprintf(fd_text, sizeof(fd_text), "%d", fd);
    int pid_length = snprintf(pid_text, sizeof(pid_text), "%ld", (long)getpid());
    int failed = fd_length < 0 || (size_t)fd_length >= sizeof(fd_text) ||
                 pid_length < 0 || (size_t)pid_length >= sizeof(pid_text);
    pid_t child = -1;
    if (!failed) {
        child = fork();
        if (child == -1) {
            perror("fork");
            failed = 1;
        } else if (child == 0) {
            if (ipc_prepare_exec() == -1)
                _exit(1);
            execl(child_path, child_path, fd_text, pid_text, filename, (char *)NULL);
            perror("execl");
            _exit(1);
        }
    } else {
        fprintf(stderr, "Не удалось подготовить параметры ребёнка\n");
    }
    if (ipc_close(fd) == -1)
        failed = 1;
    if (!failed) {
        if (fprintf(stderr, "[parent PID=%ld] child PID=%ld\n",
                    (long)getpid(), (long)child) < 0)
            failed = 1;
        else
            failed = exchange_numbers(data, child);
    }
    if (child > 0 && finish_child(child, failed || data->state != MAP_STOP))
        failed = 1;
    if (ipc_unmap(data) == -1)
        failed = 1;
    return failed;
}
