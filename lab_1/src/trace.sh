#!/bin/sh
set -eu

if [ "$(uname -s)" != Linux ]; then
    printf 'Для профилирования через strace нужен Linux, например Ubuntu\n' >&2
    exit 1
fi
for program in strace nano; do
    if ! command -v "$program" >/dev/null 2>&1; then
        printf 'Не найдена программа %s\n' "$program" >&2
        exit 1
    fi
done

script_dir=$(CDPATH= cd "$(dirname "$0")" && pwd)
log_root="$script_dir/../report/logs"
mkdir -p "$log_root"
run_dir=$(mktemp -d "$log_root/nano-$(date -u +%Y%m%dT%H%M%SZ)-XXXXXX")
work_dir="$script_dir/build/$(basename "$run_dir")"
mkdir -p "$work_dir"
printf 'Исходная строка\n' > "$work_dir/example.txt"

{
    printf 'Дата UTC: %s\n' "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
    uname -a
    if [ -r /etc/os-release ]; then cat /etc/os-release; fi
    nano --version
    strace --version
} > "$run_dir/environment.txt"

printf 'В nano добавьте строку, сохраните файл: Ctrl+O, Enter, затем выйдите: Ctrl+X\n'
printf 'Трасса будет сохранена в %s/nano.trace\n' "$run_dir"
trace_status=0
# exec сохраняет PID оболочки при замене её на nano
strace -f -tt -T -yy -o "$run_dir/nano.trace" \
    sh -c 'printf "nano PID=%s\n" "$$"; exec nano "$1"' \
    sh "$work_dir/example.txt" || trace_status=$?

printf '\nКод завершения: %s\n' "$trace_status" >> "$run_dir/environment.txt"
cp "$work_dir/example.txt" "$run_dir/example.txt"
if [ "$trace_status" -ne 0 ]; then
    printf 'Профилирование завершилось с ошибкой, код %s\n' "$trace_status" >&2
    exit "$trace_status"
fi
printf 'Трасса и сохранённый файл: %s\n' "$run_dir"
