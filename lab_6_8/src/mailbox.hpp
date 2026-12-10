#ifndef MAILBOX_HPP
#define MAILBOX_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using Token = std::uint64_t;

struct Packet {
    std::uint64_t sequence;
    std::int64_t deadline;
    std::vector<Token> route;
    std::size_t hop;
    bool response;
    std::string payload;
};

struct CloseSocket {
    void operator()(void *socket) const noexcept;
};

struct CloseContext {
    void operator()(void *context) const noexcept;
};

struct Link {
    Token peer = 0;
    std::unique_ptr<void, CloseSocket> socket;
};

class Mailbox {
public:
    Mailbox(std::string directory, Token self);

    void *inbox() const;
    std::optional<Packet> receive();
    bool send(Link &link, const Packet &packet);

private:
    std::string endpoint(Token peer) const;
    std::unique_ptr<void, CloseSocket> open_socket(int type);

    std::string directory_;
    std::unique_ptr<void, CloseContext> context_;
    std::unique_ptr<void, CloseSocket> inbox_;
};

std::string socket_path(const std::string &directory, Token peer);
std::optional<int> parse_int(const std::string &text);
std::int64_t monotonic_ms();
void install_stop_handlers();
bool stopping();

#endif
