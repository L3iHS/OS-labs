#include "game.hpp"
#include "ipc.hpp"
#include "scores.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <map>
#include <sstream>
#include <unistd.h>

namespace {
struct Player {
    std::string login, room;
    bool disconnected = false;
};

struct Match {
    int player[2];
    int turn = 0;
    Board board[2];

    Match(int creator, std::mt19937& rng) : player{creator, -1}, board{Board(rng), Board(rng)} {}

    std::string view(int who) const {
        int i = player[0] == who ? 0 : 1;
        std::string status = player[1] < 0 ? "Ожидание соперника" :
                             (i == turn ? "Ваш ход" : "Ход соперника");
        return status + "\n" + render(board[i], board[1 - i]);
    }
};

class Lobby {
    Channel& channel;
    Scores scores;
    std::array<Player, capacity> users;
    std::map<std::string, Match> rooms;
    std::mt19937 rng{std::random_device{}()};

    std::string finish(int winner, int loser, const std::string& reason, int caller) {
        std::string name = users[winner].room;
        const auto& win = users[winner].login;
        const auto& loss = users[loser].login;
        std::string suffix = " | " + name + " | " + reason;
        try {
            scores.record(win, loss);
        } catch (const std::exception& e) {
            std::cerr << "scores: " << e.what() << '\n';
            suffix += " | Ошибка записи. Счёт не изменён";
        }
        std::cout << "end room=" << name << " winner=" << win
                  << " loser=" << loss << suffix << std::endl;
        rooms.erase(name);
        users[winner].room.clear();
        users[loser].room.clear();
        channel.deliver(caller == winner ? loser : winner,
                        (caller == winner ? "Поражение" : "Победа") + suffix, true);
        return (caller == winner ? "Победа" : "Поражение") + suffix;
    }

    std::string leave(int id) {
        Player& user = users[id];
        if (user.room.empty()) return "ERR Вы вне игры";
        const Match& match = rooms.at(user.room);
        int other = match.player[0] == id ? match.player[1] : match.player[0];
        if (other < 0 || users[other].disconnected) {
            if (other >= 0) users[other].room.clear();
            rooms.erase(user.room);
            user.room.clear();
            return "Комната закрыта";
        }
        return finish(other, id, user.login + " покинул игру", id);
    }

    std::string shoot(int id, Match& match, const std::string& coord) {
        if (match.player[1] < 0) return "ERR Ожидание соперника";
        if (match.player[match.turn] != id) return "ERR Сейчас ход соперника";
        int pos = coordinate(coord);
        if (pos < 0) return "ERR Нужна координата A1–J10";
        int defender = 1 - match.turn;
        int other = match.player[defender];
        Result result = match.board[defender].fire(pos);
        if (result == Result::repeat) return "ERR Эта клетка уже открыта";
        std::string line = users[id].login + " " + coord + " — ";
        if (result == Result::win)
            return finish(id, other, line + "все корабли потоплены", id);
        if (result == Result::miss) {
            line += "мимо";
            match.turn = defender;
        } else {
            line += result == Result::sunk ? "потоплен" : "попадание";
        }
        channel.deliver(other, line + "\n" + match.view(other), true);
        return line + "\n" + match.view(id);
    }

    std::string dispatch(int id, const std::string& text) {
        Player& user = users[id];
        std::istringstream in(text);
        std::string cmd, arg, extra;
        in >> cmd >> arg;
        if (in >> extra) return "ERR Лишние аргументы";
        if (user.login.empty()) {
            if (cmd != "login" || !valid_name(arg)) return "ERR Логин из 1–20 символов A–Z, a–z, 0–9, _ или -";
            for (const auto& p : users)
                if (p.login == arg) return "ERR Логин занят";
            user.login = arg;
            return "Вход выполнен, " + arg;
        }
        if (cmd == "create" || cmd == "join") {
            if (!user.room.empty()) return "ERR Сначала выйдите из текущей игры";
            if (!valid_name(arg)) return "ERR Имя комнаты из 1–20 символов A–Z, a–z, 0–9, _ или -";
            if (cmd == "create") {
                if (!rooms.try_emplace(arg, id, rng).second) return "ERR Имя комнаты занято";
                user.room = arg;
                return "Создана " + arg + "\n" + rooms.at(arg).view(id);
            }
            auto it = rooms.find(arg);
            if (it == rooms.end()) return "ERR Такой комнаты нет";
            Match& match = it->second;
            if (match.player[1] >= 0) return "ERR Комната заполнена";
            user.room = arg;
            match.player[1] = id;
            int creator = match.player[0];
            channel.deliver(creator, user.login + " вошёл в " + arg + "\n" + match.view(creator), true);
            return "Игра " + arg + " против " + users[creator].login + "\n" + match.view(id);
        }
        if (cmd == "fire" || cmd == "board") {
            if (user.room.empty()) return "ERR Вы вне игры";
            Match& match = rooms.at(user.room);
            if (cmd == "fire") return shoot(id, match, arg);
            if (arg.empty()) return match.view(id);
        }
        if (!arg.empty()) return "ERR Неизвестная команда или лишний аргумент";
        if (cmd == "stats") {
            Score s = scores.lookup(user.login);
            return user.login + " | побед " + std::to_string(s.wins) +
                   " | поражений " + std::to_string(s.losses);
        }
        if (cmd == "games") {
            std::string list;
            for (const auto& [name, match] : rooms)
                if (match.player[1] < 0) list += " " + name;
            return list.empty() ? "Свободных комнат нет" : "Открыты" + list;
        }
        if (cmd == "leave") return leave(id);
        if (cmd == "quit") {
            std::string result = user.room.empty() ? "" : leave(id) + "\n";
            user = {};
            return result + "До встречи";
        }
        return "ERR Неизвестная команда. Введите help";
    }

public:
    explicit Lobby(Channel& transport) : channel(transport) {}

    void process() {
        const auto batch = channel.collect();
        // Если за один проход пропали оба игрока, определить победителя нельзя.
        for (const Request& r : batch)
            if (r.command.empty()) users[r.id].disconnected = true;
        // Сначала удаляем завершившиеся сеансы, чтобы освободить их логины.
        for (const Request& r : batch) {
            if (!r.command.empty()) continue;
            if (!users[r.id].room.empty()) leave(r.id);
            users[r.id] = {};
            channel.release(r.id);
            std::cout << "disconnect pid=" << r.pid << std::endl;
        }
        for (const Request& r : batch) {
            if (r.command.empty()) continue;
            std::string reply = dispatch(r.id, r.command);
            std::cout << "pid=" << r.pid << " " << r.command << " -> "
                      << reply.substr(0, reply.find('\n')) << std::endl;
            channel.deliver(r.id, reply);
        }
    }
};
}

int main(int argc, char** argv) {
    if (argc > 2) {
        std::cerr << "server [каталог]\n";
        return 2;
    }
    try {
        setup_signals();
        enter_directory(argc == 2 ? argv[1] : default_dir, true);
        Channel channel;
        channel.publish();
        Lobby lobby(channel);
        std::cout << "READY server pid=" << getpid() << " slots=" << capacity << std::endl;
        while (!stopping()) {
            lobby.process();
            wait_input(false);
        }
        std::cout << "STOP" << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "server: " << e.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "server: неизвестная ошибка\n";
        return 1;
    }
}
