#include "scores.hpp"
#include "game.hpp"

#include <cerrno>
#include <charconv>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

namespace {
[[noreturn]] void file_error(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

uint64_t number(const std::string& token) {
    uint64_t value = 0;
    const auto end = token.data() + token.size();
    auto result = std::from_chars(token.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end)
        throw std::runtime_error("Повреждён счётчик в scores.tsv");
    return value;
}

// Обе записи публикуются одной заменой файла. При ошибке старый файл остаётся.
void replace_file(const std::string& text) {
    char tmp[] = ".scores-XXXXXX";
    int fd = mkstemp(tmp);
    if (fd == -1) file_error("mkstemp");
    try {
        size_t offset = 0;
        while (offset < text.size()) {
            ssize_t n = write(fd, text.data() + offset, text.size() - offset);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) file_error("write scores");
            if (n == 0) throw std::runtime_error("Неполная запись статистики");
            offset += static_cast<size_t>(n);
        }
        if (fsync(fd) == -1) file_error("fsync scores");
        int rc = close(fd);
        fd = -1;
        if (rc == -1) file_error("close scores");
        if (rename(tmp, "scores.tsv") == -1) file_error("rename scores");
    } catch (...) {
        if (fd != -1 && close(fd) == -1) perror("close scores");
        if (unlink(tmp) == -1) perror("unlink scores");
        throw;
    }
}
}

Scores::Scores() {
    std::ifstream file("scores.tsv");
    if (!file) {
        if (errno == ENOENT) return;
        file_error("open scores.tsv");
    }
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream row(line);
        std::string name, wins, losses, extra;
        if (!(row >> name >> wins >> losses) || row >> extra || !valid_name(name)
            || !table.emplace(name, Score{number(wins), number(losses)}).second)
            throw std::runtime_error("Неверная строка в scores.tsv");
    }
    if (file.bad()) throw std::runtime_error("Ошибка чтения scores.tsv");
}

Score Scores::lookup(const std::string& name) const {
    auto it = table.find(name);
    return it == table.end() ? Score{} : it->second;
}

void Scores::record(const std::string& winner, const std::string& loser) {
    auto next = table;
    if (next[winner].wins == UINT64_MAX || next[loser].losses == UINT64_MAX)
        throw std::overflow_error("Переполнение счётчика");
    ++next[winner].wins;
    ++next[loser].losses;
    std::string text;
    for (const auto& [name, score] : next)
        text += name + "\t" + std::to_string(score.wins) + "\t"
                + std::to_string(score.losses) + "\n";
    replace_file(text);
    table.swap(next);
}
