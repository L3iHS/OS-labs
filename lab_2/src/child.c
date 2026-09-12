#include "common.h"

#include <stdio.h>
#include <unistd.h>

static int is_prime(long long number)
{
    if (number < 2)
        return 0;
    /* Проверяем делители до корня, деление исключает переполнение divisor * divisor */
    for (long long divisor = 2; divisor <= number / divisor; ++divisor)
        if (number % divisor == 0)
            return 0;
    return 1;
}

static int reply_to_parent(char reply)
{
    if (putchar(reply) == EOF || fflush(stdout) == EOF) {
        perror("Ответ родителю");
        return 1;
    }
    return 0;
}

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr, "Использование: child <имя файла>\n");
        return 1;
    }
    FILE *file = fopen(argv[1], "w");
    if (!file) {
        perror("Открытие файла");
        return 1;
    }
    int failed = log_event("child", "родитель PID", (long long)getppid()) != 0;
    int stop = 0;
    char line[128];
    if (!failed && reply_to_parent('1'))
        failed = 1;
    while (!failed && fgets(line, sizeof(line), stdin)) {
        long long number;
        if (!parse_number(line, &number)) {
            fprintf(stderr, "Получено некорректное целое число\n");
        } else if (number < 0 || is_prime(number)) {
            failed = log_event("child", "остановка на числе", number) != 0;
            stop = 1;
            break;
        } else if (number < 2) {
            fprintf(stderr, "0 и 1 не простые и не составные — пропускаем\n");
        } else {
            if (fprintf(file, "%lld\n", number) < 0 || fflush(file) == EOF) {
                perror("Запись в файл");
                failed = 1;
                break;
            }
            if (log_event("child", "записано составное число", number) != 0)
                failed = 1;
        }
        if (!failed && reply_to_parent('1'))
            failed = 1;
    }
    if (ferror(stdin)) {
        perror("Чтение из канала");
        failed = 1;
    }
    if (fclose(file) == EOF) {
        perror("Закрытие файла");
        failed = 1;
    }
    if (stop && !failed && reply_to_parent('0'))
        failed = 1;
    return failed;
}
