#include "mailbox.hpp"

#include <cerrno>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

#include <unistd.h>
#include <zmq.h>

namespace {
std::string execute(const std::string &command, std::map<std::string, int> &dictionary)
{
    if (command == "ping") {
        return "1";
    }

    std::istringstream in(command);
    std::string action, name, value;
    in >> action >> name;
    if (action == "set") {
        in >> value;
        dictionary.insert_or_assign(name, parse_int(value).value());
        return {};
    }
    const auto entry = dictionary.find(name);
    if (entry == dictionary.end()) {
        return "'" + name + "' not found";
    }
    return std::to_string(entry->second);
}

void run_worker(const std::string &directory, Token self, pid_t controller)
{
    Mailbox mailbox(directory, self);
    Link parent, child;
    std::map<std::string, int> dictionary;
    while (!stopping() && getppid() == controller) {
        zmq_pollitem_t event{mailbox.inbox(), 0, ZMQ_POLLIN, 0};
        if (zmq_poll(&event, 1, 100) == -1) {
            if (zmq_errno() == EINTR) {
                continue;
            }
            throw std::runtime_error(zmq_strerror(zmq_errno()));
        }
        if (!(event.revents & ZMQ_POLLIN)) {
            continue;
        }

        auto packet = mailbox.receive();
        if (!packet || packet->hop == 0 || packet->route[packet->hop] != self ||
            monotonic_ms() >= packet->deadline) {
            continue;
        }
        if (!packet->response && packet->hop + 1 < packet->route.size()) {
            ++packet->hop;
            if (!mailbox.send(child, *packet)) {
                std::cerr << "worker PID=" << getpid() << ": could not forward request\n";
            }
            continue;
        }
        if (!packet->response) {
            packet->payload = execute(packet->payload, dictionary);
            packet->response = true;
        }
        --packet->hop;
        if (!mailbox.send(parent, *packet)) {
            std::cerr << "worker PID=" << getpid() << ": could not forward reply\n";
        }
    }
}
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        std::cerr << "Usage: worker ipc_directory token controller_pid\n";
        return 1;
    }
    try {
        install_stop_handlers();
        run_worker(argv[1], std::stoull(argv[2]), std::stoi(argv[3]));
    } catch (const std::exception &error) {
        std::cerr << "worker PID=" << getpid() << ": " << error.what() << '\n';
        return 1;
    }
}
