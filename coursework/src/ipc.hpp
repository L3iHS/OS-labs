#pragma once

#include <string>
#include <vector>
#include <sys/types.h>

constexpr int capacity = 32;
constexpr size_t max_command = 96;
constexpr const char* default_dir = "fleet-data";

struct Request {
    int id;
    pid_t pid;
    std::string command; // Пустая строка означает потерю клиента.
};

struct Update {
    std::string events;
    std::string reply;
};

void setup_signals();
bool stopping();
bool wait_input(bool watch_stdin);
void enter_directory(const char* path, bool create);

struct Exchange;

class Channel {
    int fd = -1;
    int guard = -1;
    int id = -1;
    bool published = false;
    Exchange* data = nullptr;
    void map_file();

public:
    Channel() = default;
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;
    ~Channel();

    // Сервер
    void publish();
    std::vector<Request> collect();
    void release(int id);
    void deliver(int to, const std::string& message, bool event = false);

    // Клиент
    void connect();
    void submit(const std::string& command);
    Update receive();
};
