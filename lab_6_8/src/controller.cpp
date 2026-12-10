#include "mailbox.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zmq.h>

extern char **environ;

namespace {
constexpr int controller_id = -1;
constexpr int timeout_ms = 1500;

class IpcDirectory {
public:
    IpcDirectory()
    {
        if (mkdtemp(path_) == nullptr) {
            throw std::system_error(errno, std::generic_category(), "mkdtemp");
        }
    }

    ~IpcDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
        if (error) {
            std::cerr << "IPC cleanup: " << error.message() << '\n';
        }
    }

    const char *path() const { return path_; }

private:
    char path_[sizeof("/tmp/mai-os-XXXXXX")] = "/tmp/mai-os-XXXXXX";
};

struct Node {
    Token token;
    int parent;
    pid_t pid = 0;
    Link from_controller;
};

struct PendingExec {
    int id;
    std::int64_t deadline;
};

void signal_worker(pid_t pid, int signal)
{
    if (kill(pid, signal) == -1 && errno != ESRCH) {
        std::perror("kill");
    }
}

bool reap_worker(Node &node, int flags)
{
    if (node.pid == 0) {
        return true;
    }
    for (;;) {
        const pid_t result = waitpid(node.pid, nullptr, flags);
        if (result > 0 || (result == -1 && errno == ECHILD)) {
            node.pid = 0;
            node.from_controller.socket.reset();
            return true;
        }
        if (result == 0) {
            return false;
        }
        if (errno != EINTR) {
            std::perror("waitpid");
            return false;
        }
    }
}

bool stop_worker(Node &node)
{
    using namespace std::chrono_literals;
    if (node.pid == 0) {
        return true;
    }
    signal_worker(node.pid, SIGTERM);
    const auto deadline = std::chrono::steady_clock::now() + 500ms;
    while (!reap_worker(node, WNOHANG)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            signal_worker(node.pid, SIGKILL);
            return reap_worker(node, 0);
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

class Controller {
public:
    explicit Controller(std::string worker)
        : worker_(std::move(worker)), mailbox_(directory_.path(), 0) {}

    ~Controller()
    {
        for (auto &[id, node] : nodes_) {
            if (node.pid != 0) {
                signal_worker(node.pid, SIGTERM);
            }
        }
        for (auto &[id, node] : nodes_) {
            stop_worker(node);
        }
    }

    void run()
    {
        std::string input;
        while (!done_ && !stopping()) {
            if (!pump(true)) {
                continue;
            }
            char buffer[4096];
            const auto count = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (count < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw std::system_error(errno, std::generic_category(), "read");
            }
            if (count == 0) {
                handle(input);
                break;
            }
            input.append(buffer, static_cast<std::size_t>(count));
            std::size_t offset = 0;
            while (!done_ && !stopping()) {
                const auto newline = input.find('\n', offset);
                if (newline == std::string::npos) {
                    break;
                }
                handle(input.substr(offset, newline - offset));
                offset = newline + 1;
                receive_replies();
            }
            input.erase(0, offset);
        }
        drain();
    }

private:
    bool pump(bool read_input)
    {
        zmq_pollitem_t events[] = {
            {mailbox_.inbox(), 0, ZMQ_POLLIN, 0},
            {nullptr, STDIN_FILENO, ZMQ_POLLIN, 0},
        };
        if (zmq_poll(events, read_input ? 2 : 1, 50) == -1) {
            if (zmq_errno() == EINTR) {
                return false;
            }
            throw std::runtime_error(zmq_strerror(zmq_errno()));
        }
        if (events[0].revents & ZMQ_POLLIN) {
            receive_replies();
        }
        for (auto &[id, node] : nodes_) {
            reap_worker(node, WNOHANG);
        }
        expire_requests();
        return read_input && (events[1].revents & (ZMQ_POLLIN | ZMQ_POLLERR));
    }

    void receive_replies()
    {
        while (!stopping()) {
            const auto packet = mailbox_.receive();
            if (!packet) {
                break;
            }
            if (!packet->response || packet->hop != 0 || monotonic_ms() >= packet->deadline) {
                continue;
            }
            if (packet->sequence == probe_sequence_) {
                probe_answered_ = packet->payload == "1";
                continue;
            }
            const auto pending = pending_.find(packet->sequence);
            if (pending == pending_.end()) {
                continue;
            }
            std::cout << "Ok:" << pending->second.id;
            if (!packet->payload.empty()) {
                std::cout << ": " << packet->payload;
            }
            std::cout << '\n';
            pending_.erase(pending);
        }
    }

    void expire_requests()
    {
        const auto now = monotonic_ms();
        for (auto it = pending_.begin(); it != pending_.end();) {
            if (it->second.deadline <= now) {
                exec_error(it->second.id, "Node is unavailable");
                it = pending_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void drain()
    {
        while (!pending_.empty() && !stopping()) {
            pump(false);
        }
    }

    std::vector<Token> route(int id) const
    {
        std::vector<Token> path;
        for (; id != controller_id; id = nodes_.at(id).parent) {
            const Node &node = nodes_.at(id);
            if (node.pid == 0) {
                return {};
            }
            path.push_back(node.token);
        }
        path.push_back(0);
        std::reverse(path.begin(), path.end());
        return path;
    }

    Link &root_link(Token root)
    {
        for (auto &[id, node] : nodes_) {
            if (node.token == root) {
                return node.from_controller;
            }
        }
        throw std::logic_error("Unknown chain head");
    }

    bool probe(std::vector<Token> path)
    {
        if (path.empty() || stopping()) {
            return false;
        }
        Packet request{++sequence_, monotonic_ms() + timeout_ms, std::move(path), 1, false, "ping"};
        probe_sequence_ = request.sequence;
        probe_answered_ = false;
        if (mailbox_.send(root_link(request.route[1]), request)) {
            while (!probe_answered_ && !stopping() && monotonic_ms() < request.deadline) {
                pump(false);
            }
        }
        probe_sequence_ = 0;
        return probe_answered_;
    }

    auto find_child(int id)
    {
        return std::find_if(nodes_.begin(), nodes_.end(), [id](const auto &entry) {
            return entry.second.parent == id;
        });
    }

    void create(int id, int parent)
    {
        if (nodes_.count(id)) {
            std::cout << "Error: Already exists\n";
            return;
        }
        if (parent != controller_id && !nodes_.count(parent)) {
            std::cout << "Error: Parent not found\n";
            return;
        }

        // Finish requests that still use the old links before splicing a chain.
        drain();
        auto path = route(parent);
        if (parent != controller_id && !probe(path)) {
            std::cout << "Error: Parent is unavailable\n";
            return;
        }
        if (stopping()) {
            return;
        }
        auto following = parent != controller_id ? find_child(parent) : nodes_.end();
        Node &node = nodes_.emplace(id, Node{++next_token_, parent, 0, {}}).first->second;
        std::string token = std::to_string(node.token);
        std::string supervisor = std::to_string(getpid());
        char *args[] = {worker_.data(), const_cast<char *>(directory_.path()),
                        token.data(), supervisor.data(), nullptr};
        const int status = posix_spawn(&node.pid, worker_.c_str(), nullptr, nullptr, args, environ);
        if (status != 0) {
            nodes_.erase(id);
            std::cout << "Error: " << std::generic_category().message(status) << '\n';
            return;
        }

        path.push_back(node.token);
        if (!probe(std::move(path))) {
            if (stop_worker(node)) {
                nodes_.erase(id);
            }
            std::cout << "Error: Worker did not start\n";
            return;
        }
        if (following != nodes_.end()) {
            following->second.parent = id;
        }
        std::cout << "Ok: " << node.pid << '\n';
    }

    void remove(int id)
    {
        const auto entry = nodes_.find(id);
        if (entry == nodes_.end()) {
            std::cout << "Error: Not found\n";
            return;
        }
        drain();
        if (!probe(route(id))) {
            std::cout << "Error: Node is unavailable\n";
            return;
        }
        if (!stop_worker(entry->second)) {
            std::cout << "Error: Could not stop node\n";
            return;
        }
        const auto following = find_child(id);
        if (following != nodes_.end()) {
            following->second.parent = entry->second.parent;
        }
        nodes_.erase(entry);
        std::cout << "Ok\n";
    }

    static void exec_error(int id, const char *message)
    {
        std::cout << "Error:" << id << ": " << message << '\n';
    }

    void execute(int id, const std::vector<std::string> &words)
    {
        if (!nodes_.count(id)) {
            exec_error(id, "Not found");
            return;
        }
        if (words.size() < 3 || words.size() > 4 ||
            words[2].find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789")
                != std::string::npos ||
            (words.size() == 4 && !parse_int(words[3]))) {
            exec_error(id, "Expected name [integer] with an alphanumeric name");
            return;
        }

        auto path = route(id);
        if (path.empty()) {
            exec_error(id, "Node is unavailable");
            return;
        }
        std::string payload = "get " + words[2];
        if (words.size() == 4) {
            payload = "set " + words[2] + ' ' + words[3];
        }
        Packet request{++sequence_, monotonic_ms() + timeout_ms, std::move(path), 1, false,
                       std::move(payload)};
        if (!mailbox_.send(root_link(request.route[1]), request)) {
            exec_error(id, "Node is unavailable");
            return;
        }
        pending_.emplace(request.sequence, PendingExec{id, request.deadline});
    }

    void handle(const std::string &line)
    {
        std::istringstream in(line);
        std::vector<std::string> words;
        for (std::string word; in >> word;) {
            words.push_back(std::move(word));
        }
        if (words.empty()) {
            return;
        }
        const std::string &command = words[0];
        if (command == "exit" && words.size() == 1) {
            done_ = true;
            return;
        }
        const auto id = words.size() >= 2 ? parse_int(words[1]) : std::nullopt;
        if (!id || *id == controller_id) {
            std::cout << "Error: Expected an integer node id different from -1\n";
            return;
        }
        if (command == "create" && (words.size() == 2 || words.size() == 3)) {
            const auto parent = words.size() == 3 ? parse_int(words[2]) : controller_id;
            if (parent) {
                create(*id, *parent);
            } else {
                std::cout << "Error: Expected an integer parent id\n";
            }
        } else if (command == "remove" && words.size() == 2) {
            remove(*id);
        } else if (command == "exec") {
            execute(*id, words);
        } else if (command == "ping" && words.size() == 2) {
            if (!nodes_.count(*id)) {
                std::cout << "Error: Not found\n";
            } else {
                const bool available = probe(route(*id));
                std::cout << "Ok: " << (available ? 1 : 0) << '\n';
            }
        } else {
            std::cout << "Error: Invalid command\n";
        }
    }

    std::string worker_;
    IpcDirectory directory_;
    Mailbox mailbox_;
    std::map<int, Node> nodes_;
    std::map<std::uint64_t, PendingExec> pending_;
    Token next_token_ = 0;
    std::uint64_t sequence_ = 0;
    std::uint64_t probe_sequence_ = 0;
    bool probe_answered_ = false;
    bool done_ = false;
};
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        std::cerr << "Usage: controller ./worker\n";
        return 1;
    }
    std::cout << std::unitbuf;
    try {
        install_stop_handlers();
        Controller controller(argv[1]);
        controller.run();
    } catch (const std::exception &error) {
        std::cerr << "controller PID=" << getpid() << ": " << error.what() << '\n';
        return 1;
    }
}
