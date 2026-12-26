#include "ipc.hpp"

#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <system_error>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

struct Slot {
    pid_t pid;
    char command[max_command + 1];
    char reply[2048];
    char events[4096];
};

struct Exchange {
    Slot slots[capacity];
};

namespace {
constexpr const char* filename = "exchange.bin";
constexpr int server_byte = 0;
constexpr int mutex_byte = capacity + 1;
volatile sig_atomic_t interrupted = 0;
sigset_t wait_mask;

[[noreturn]] void fail(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

void handler(int signal) {
    if (signal != SIGUSR1) interrupted = 1;
}

struct flock region(int byte, short type) {
    struct flock lock{};
    lock.l_type = type;
    lock.l_whence = SEEK_SET;
    lock.l_start = byte;
    lock.l_len = 1;
    return lock;
}

// Байт 0 принадлежит серверу, байты 1..capacity закреплены за клиентами.
// Ядро снимает блокировку владельца при завершении процесса, включая SIGKILL.
pid_t owner(int fd, int byte) {
    auto lock = region(byte, F_WRLCK);
    if (fcntl(fd, F_GETLK, &lock) == -1) fail("fcntl F_GETLK");
    return lock.l_type == F_UNLCK ? 0 : lock.l_pid;
}

void claim(int fd, int byte) {
    auto lock = region(byte, F_WRLCK);
    if (fcntl(fd, F_SETLK, &lock) == -1) fail("fcntl F_SETLK");
}

class Guard {
    int fd;
public:
    explicit Guard(int file) : fd(file) {
        auto lock = region(mutex_byte, F_WRLCK);
        while (fcntl(fd, F_SETLKW, &lock) == -1)
            if (errno != EINTR) fail("fcntl F_SETLKW");
    }
    ~Guard() {
        auto lock = region(mutex_byte, F_UNLCK);
        if (fcntl(fd, F_SETLK, &lock) == -1) {
            perror("fcntl F_UNLCK");
            _exit(1); // Закрытие дескриптора освободит блокировки.
        }
    }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
};

void notify(pid_t peer) {
    if (peer > 0 && kill(peer, SIGUSR1) == -1 && errno != ESRCH) fail("kill SIGUSR1");
}

template<size_t N> void store(char (&dst)[N], const std::string& text) {
    if (text.size() >= N) throw std::length_error("Переполнение сообщения");
    text.copy(dst, N - 1);
    dst[text.size()] = '\0';
}

template<size_t N> std::string load(const char (&src)[N]) {
    size_t length = strnlen(src, N);
    if (length == N) throw std::runtime_error("Повреждено сообщение в файле обмена");
    return std::string(src, length);
}
}

void setup_signals() {
    sigset_t blocked;
    if (sigemptyset(&blocked) == -1) fail("sigemptyset");
    for (int sig : {SIGUSR1, SIGINT, SIGTERM, SIGHUP})
        if (sigaddset(&blocked, sig) == -1) fail("sigaddset");
    if (sigprocmask(SIG_BLOCK, &blocked, &wait_mask) == -1) fail("sigprocmask");
    struct sigaction action{};
    action.sa_handler = handler;
    if (sigemptyset(&action.sa_mask) == -1) fail("sigemptyset");
    for (int sig : {SIGUSR1, SIGINT, SIGTERM, SIGHUP}) {
        if (sigdelset(&wait_mask, sig) == -1) fail("sigdelset");
        if (sigaction(sig, &action, nullptr) == -1) fail("sigaction");
    }
}

bool stopping() { return interrupted != 0; }

bool wait_input(bool watch_stdin) {
    fd_set input;
    FD_ZERO(&input);
    if (watch_stdin) FD_SET(STDIN_FILENO, &input);
    // Сигналы разблокированы только внутри pselect. Тайм-аут нужен для SIGKILL соседа.
    timespec timeout{0, 250000000};
    int ready = pselect(watch_stdin ? 1 : 0, &input, nullptr, nullptr, &timeout, &wait_mask);
    if (ready < 0 && errno != EINTR) fail("pselect");
    return ready > 0;
}

void enter_directory(const char* path, bool create) {
    if (!path[0] || strnlen(path, PATH_MAX) == PATH_MAX)
        throw std::invalid_argument("Путь к каталогу пуст или слишком длинный");
    if (create && mkdir(path, 0700) == -1 && errno != EEXIST) fail("mkdir");
    if (chdir(path) == -1) fail("Каталог игры недоступен");
    struct stat info{};
    if (stat(".", &info) == -1) fail("stat");
    if (info.st_uid != geteuid() || (info.st_mode & 0077))
        throw std::runtime_error("Нужен отдельный каталог текущего пользователя с правами 0700");
}

void Channel::map_file() {
    void* addr = mmap(nullptr, sizeof(Exchange), PROT_READ | PROT_WRITE,
                      MAP_SHARED, fd, 0);
    if (addr == MAP_FAILED) fail("mmap");
    data = static_cast<Exchange*>(addr);
}

void Channel::publish() {
    guard = open(".", O_RDONLY | O_DIRECTORY);
    if (guard == -1) fail("open directory");
    if (flock(guard, LOCK_EX | LOCK_NB) == -1) fail("Каталог уже занят или недоступен");

    // После аварии создаём новый inode. Старые отображения остаются изолированы.
    if (unlink(filename) == -1 && errno != ENOENT) fail("unlink");
    fd = open(filename, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd == -1) fail("open exchange");
    published = true;
    if (ftruncate(fd, sizeof(Exchange)) == -1) fail("ftruncate");
    map_file();
    claim(fd, server_byte);
}

void Channel::connect() {
    fd = open(filename, O_RDWR | O_NOFOLLOW);
    if (fd == -1) fail("Сначала запустите сервер");
    struct stat info{};
    if (fstat(fd, &info) == -1) fail("fstat");
    if (!S_ISREG(info.st_mode) || info.st_size != sizeof(Exchange) || owner(fd, server_byte) <= 0)
        throw std::runtime_error("Сервер недоступен или версия протокола отличается");
    map_file();
    Guard guard_lock(fd);
    for (int i = 0; i < capacity; ++i) {
        if (data->slots[i].pid != 0) continue;
        claim(fd, i + 1);
        id = i;
        data->slots[i].pid = getpid();
        return;
    }
    throw std::runtime_error("Сервер заполнен");
}

void Channel::submit(const std::string& command) {
    if (command.empty() || command.find('\0') != std::string::npos)
        throw std::invalid_argument("Пустая или двоичная команда");
    Guard lock(fd);
    pid_t server = owner(fd, server_byte);
    if (server <= 0) throw std::runtime_error("Связь с сервером потеряна");
    store(data->slots[id].command, command);
    notify(server);
}

Update Channel::receive() {
    Guard lock(fd);
    if (owner(fd, server_byte) <= 0) throw std::runtime_error("Связь с сервером потеряна");
    Slot& slot = data->slots[id];
    Update update{load(slot.events), load(slot.reply)};
    slot.events[0] = slot.reply[0] = '\0';
    return update;
}

std::vector<Request> Channel::collect() {
    std::vector<Request> work;
    Guard lock(fd);
    for (int i = 0; i < capacity; ++i) {
        Slot& slot = data->slots[i];
        if (slot.pid == 0) continue;
        if (owner(fd, i + 1) != slot.pid) {
            work.push_back({i, slot.pid, {}});
        } else if (slot.command[0]) {
            work.push_back({i, slot.pid, std::string(slot.command, strnlen(slot.command, max_command))});
            slot.command[0] = '\0';
        }
    }
    return work;
}

void Channel::release(int client) {
    Guard lock(fd);
    data->slots[client] = {};
}

void Channel::deliver(int to, const std::string& message, bool event) {
    Guard lock(fd);
    Slot& slot = data->slots[to];
    if (slot.pid <= 0 || owner(fd, to + 1) != slot.pid) return;
    if (event) {
        std::string text = load(slot.events);
        if (text.size() + message.size() + 1 >= sizeof(slot.events))
            text = "Часть уведомлений пропущена. Проверьте board и stats.\n";
        store(slot.events, text + message + "\n");
    } else {
        store(slot.reply, message);
    }
    notify(slot.pid);
}

Channel::~Channel() {
    if (published && unlink(filename) == -1) perror("unlink exchange");
    if (data && munmap(data, sizeof(Exchange)) == -1) perror("munmap");
    if (fd != -1 && close(fd) == -1) perror("close exchange");
    if (guard != -1 && close(guard) == -1) perror("close directory");
}
