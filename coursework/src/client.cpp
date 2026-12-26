#include "ipc.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

namespace {
const char* help =
    "create ИМЯ  создать игру       join ИМЯ  войти в игру\n"
    "games       список комнат      stats     мой счёт\n"
    "board       показать поля      fire B7   сделать ход\n"
    "leave       покинуть игру      quit      выйти из программы\n"
    "Флот расставляется автоматически. После попадания ходите ещё раз.\n"
    "Выход после начала партии засчитывается как поражение.";

void show_events(const std::string& events) {
    if (!events.empty()) std::cout << "\n! " << events << std::flush;
}

class Client {
    Channel channel;
    std::string pending;
    bool interactive = isatty(STDIN_FILENO);

    void print_reply(const std::string& text) const {
        std::cout << text << (interactive ? "\n" : "\n.\n") << std::flush;
    }

    bool request(const std::string& text) {
        channel.submit(text);
        using Clock = std::chrono::steady_clock;
        auto deadline = Clock::now() + std::chrono::seconds(10);
        while (!stopping()) {
            auto update = channel.receive();
            show_events(update.events);
            if (!update.reply.empty()) {
                print_reply(update.reply);
                return update.reply.compare(0, 4, "ERR ") != 0;
            }
            if (Clock::now() >= deadline) throw std::runtime_error("Сервер не отвечает");
            wait_input(false);
        }
        return false;
    }

    // Чтение через read сохраняет команды, поступившие одной порцией из pipe.
    std::string next_line(const char* prompt, bool online) {
        if (interactive) std::cout << prompt << std::flush;
        std::string line;
        while (!stopping()) {
            if (!pending.empty()) {
                auto end = pending.find('\n');
                size_t count = end == std::string::npos ? pending.size() : end;
                // Один байт для CR перед LF и ещё один для обнаружения длинной строки.
                line.append(pending, 0, std::min(count, max_command + 2 - line.size()));
                if (end != std::string::npos) {
                    pending.erase(0, end + 1);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    break;
                }
                pending.clear();
            }
            if (online) {
                auto update = channel.receive();
                if (!update.events.empty()) {
                    show_events(update.events);
                    if (interactive) std::cout << prompt << std::flush;
                }
            }
            if (!wait_input(true)) continue;
            char buf[1024];
            ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
            if (n == -1 && errno == EINTR) continue;
            if (n == -1) throw std::system_error(errno, std::generic_category(), "read");
            if (n == 0 && line.empty()) return online ? "quit" : "";
            if (n == 0) break;
            pending.assign(buf, static_cast<size_t>(n));
        }
        return line;
    }

public:
    int run(const char* name) {
        std::string login = name ? name : next_line("Логин > ", false);
        if (login.empty() || login.size() > 20 || login.find_first_of(" \t\r\n") != std::string::npos)
            throw std::invalid_argument("Ожидается логин длиной 1–20 символов без пробелов");
        channel.connect();
        std::cout << "client pid=" << getpid() << '\n';
        if (!request("login " + login)) return 1;
        if (interactive) std::cout << help << '\n';
        while (!stopping()) {
            std::string line = next_line("ход > ", true);
            if (stopping()) break;
            if (line.size() > max_command || line.find('\0') != std::string::npos) {
                print_reply("ERR Неверная команда");
                continue;
            }
            auto first = line.find_first_not_of(" \t");
            if (first == std::string::npos) continue;
            line = line.substr(first, line.find_last_not_of(" \t") - first + 1);
            if (line == "help") {
                print_reply(help);
                continue;
            }
            request(line);
            if (line == "quit") break;
        }
        return 0;
    }
};
}

int main(int argc, char** argv) {
    if (argc > 3) {
        std::cerr << "client [логин [каталог]]\n";
        return 2;
    }
    try {
        setup_signals();
        enter_directory(argc == 3 ? argv[2] : default_dir, false);
        return Client{}.run(argc >= 2 ? argv[1] : nullptr);
    } catch (const std::exception& e) {
        std::cerr << "client: " << e.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "client: неизвестная ошибка\n";
        return 1;
    }
}
