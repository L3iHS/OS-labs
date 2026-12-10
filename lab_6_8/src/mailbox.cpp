#include "mailbox.hpp"

#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <zmq.h>

namespace {
volatile std::sig_atomic_t stop_requested = 0;

void request_stop(int)
{
    stop_requested = 1;
}

std::runtime_error zmq_error(const std::string &operation)
{
    return std::runtime_error(operation + ": " + zmq_strerror(zmq_errno()));
}

std::string encode(const Packet &packet)
{
    std::ostringstream out;
    out << packet.sequence << ' ' << packet.deadline << ' ' << packet.hop << ' ' << packet.response;
    for (Token peer : packet.route) {
        out << ' ' << peer;
    }
    out << '\n' << packet.payload;
    return out.str();
}

Packet decode(const std::string &message)
{
    const auto separator = message.find('\n');
    if (separator == std::string::npos) {
        throw std::runtime_error("Invalid message");
    }
    std::istringstream header(message.substr(0, separator));
    Packet packet{};
    if (!(header >> packet.sequence >> packet.deadline >> packet.hop >> packet.response)) {
        throw std::runtime_error("Invalid message header");
    }
    Token peer;
    while (header >> peer) {
        packet.route.push_back(peer);
    }
    if (!header.eof() || packet.route.size() < 2 || packet.route.front() != 0 ||
        packet.hop >= packet.route.size()) {
        throw std::runtime_error("Invalid message route");
    }
    packet.payload = message.substr(separator + 1);
    return packet;
}
}

void CloseSocket::operator()(void *socket) const noexcept
{
    if (zmq_close(socket) == -1) {
        std::fprintf(stderr, "zmq_close: %s\n", zmq_strerror(zmq_errno()));
    }
}

void CloseContext::operator()(void *context) const noexcept
{
    while (zmq_ctx_term(context) == -1) {
        if (zmq_errno() != EINTR) {
            std::fprintf(stderr, "zmq_ctx_term: %s\n", zmq_strerror(zmq_errno()));
            break;
        }
    }
}

std::string socket_path(const std::string &directory, Token peer)
{
    return directory + '/' + std::to_string(peer);
}

Mailbox::Mailbox(std::string directory, Token self)
    : directory_(std::move(directory)), context_(zmq_ctx_new())
{
    if (!context_) {
        throw zmq_error("zmq_ctx_new");
    }
    inbox_ = open_socket(ZMQ_PULL);
    if (zmq_bind(inbox(), endpoint(self).c_str()) == -1) {
        throw zmq_error("zmq_bind");
    }
}

void *Mailbox::inbox() const
{
    return inbox_.get();
}

std::string Mailbox::endpoint(Token peer) const
{
    return "ipc://" + socket_path(directory_, peer);
}

std::unique_ptr<void, CloseSocket> Mailbox::open_socket(int type)
{
    std::unique_ptr<void, CloseSocket> socket(zmq_socket(context_.get(), type));
    if (!socket) {
        throw zmq_error("zmq_socket");
    }
    const int linger = 0;
    if (zmq_setsockopt(socket.get(), ZMQ_LINGER, &linger, sizeof(linger)) == -1) {
        throw zmq_error("zmq_setsockopt(ZMQ_LINGER)");
    }
    return socket;
}

bool Mailbox::send(Link &link, const Packet &packet)
{
    const Token peer = packet.route.at(packet.hop);
    if (!link.socket || link.peer != peer) {
        auto socket = open_socket(ZMQ_PUSH);
        if (zmq_connect(socket.get(), endpoint(peer).c_str()) == -1) {
            throw zmq_error("zmq_connect");
        }
        link.socket = std::move(socket);
        link.peer = peer;
    }

    const std::string message = encode(packet);
    for (;;) {
        if (zmq_send(link.socket.get(), message.data(), message.size(), ZMQ_DONTWAIT) >= 0) {
            return true;
        }
        const int error = zmq_errno();
        if (error == EAGAIN || (error == EINTR && stopping())) {
            return false;
        }
        if (error != EINTR) {
            throw zmq_error("zmq_send");
        }
    }
}

std::optional<Packet> Mailbox::receive()
{
    zmq_msg_t message;
    if (zmq_msg_init(&message) == -1) {
        throw zmq_error("zmq_msg_init");
    }

    std::string contents;
    int error = 0;
    try {
        if (zmq_msg_recv(&message, inbox(), ZMQ_DONTWAIT) == -1) {
            error = zmq_errno();
        } else {
            contents.assign(static_cast<const char *>(zmq_msg_data(&message)),
                            zmq_msg_size(&message));
        }
    } catch (...) {
        if (zmq_msg_close(&message) == -1) {
            std::fprintf(stderr, "zmq_msg_close: %s\n", zmq_strerror(zmq_errno()));
        }
        throw;
    }
    if (zmq_msg_close(&message) == -1) {
        throw zmq_error("zmq_msg_close");
    }
    if (error == EAGAIN || error == EINTR) {
        return std::nullopt;
    }
    if (error != 0) {
        throw std::runtime_error(std::string("zmq_msg_recv: ") + zmq_strerror(error));
    }
    return decode(contents);
}

std::optional<int> parse_int(const std::string &text)
{
    const char *first = text.data();
    const char *last = first + text.size();
    if (!text.empty() && text.front() == '+') {
        ++first;
        if (first == last || *first < '0' || *first > '9') {
            return std::nullopt;
        }
    }
    int value;
    const auto result = std::from_chars(first, last, value);
    if (result.ec != std::errc{} || result.ptr != last) {
        return std::nullopt;
    }
    return value;
}

std::int64_t monotonic_ms()
{
    struct timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now) == -1) {
        throw std::system_error(errno, std::generic_category(), "clock_gettime");
    }
    return static_cast<std::int64_t>(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}

void install_stop_handlers()
{
    struct sigaction action{};
    action.sa_handler = request_stop;
    if (sigemptyset(&action.sa_mask) == -1 || sigaction(SIGINT, &action, nullptr) == -1 ||
        sigaction(SIGTERM, &action, nullptr) == -1) {
        throw std::runtime_error("Could not install signal handlers");
    }
}

bool stopping()
{
    return stop_requested != 0;
}
