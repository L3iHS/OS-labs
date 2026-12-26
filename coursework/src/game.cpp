#include "game.hpp"

#include <algorithm>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <stdexcept>

bool valid_name(const std::string& name) {
    return !name.empty() && name.size() <= 20 &&
           name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                  "abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos;
}

int coordinate(const std::string& text) {
    if (text.size() < 2 || text.size() > 3) return -1;
    char c = text[0];
    if (c >= 'a' && c <= 'j') c -= 'a' - 'A';
    if (c < 'A' || c > 'J') return -1;
    if (text.substr(1) == "10") return 9 * side + c - 'A';
    if (text.size() != 2 || text[1] < '1' || text[1] > '9') return -1;
    return (text[1] - '1') * side + c - 'A';
}

bool Board::fits(int pos, int step, int length) const {
    if (step == 1 && pos % side + length > side) return false;
    if (pos + step * (length - 1) >= cells) return false;
    for (int k = 0; k < length; ++k, pos += step) {
        const int x = pos % side, y = pos / side;
        for (int row = std::max(0, y - 1); row <= std::min(side - 1, y + 1); ++row)
            for (int col = std::max(0, x - 1); col <= std::min(side - 1, x + 1); ++col)
                if (ship[row * side + col]) return false;
    }
    return true;
}

// Перебор с возвратом исключает бесконечные попытки в тесном углу.
bool Board::place(std::mt19937& rng, size_t index) {
    if (index == fleet.size()) return true;
    std::array<int, 2 * cells> options{};
    std::iota(options.begin(), options.end(), 0);
    std::shuffle(options.begin(), options.end(), rng);
    for (int option : options) {
        int start = option % cells, step = option < cells ? 1 : side;
        if (!fits(start, step, fleet[index])) continue;
        for (int k = 0; k < fleet[index]; ++k)
            ship[start + k * step] = static_cast<unsigned char>(index + 1);
        if (place(rng, index + 1)) return true;
        for (int k = 0; k < fleet[index]; ++k) ship[start + k * step] = 0;
    }
    return false;
}

Board::Board(std::mt19937& rng) {
    if (!place(rng, 0)) throw std::logic_error("Не удалось расставить флот");
}

Result Board::fire(int pos) {
    if (pos < 0 || pos >= cells) throw std::out_of_range("Координата");
    if (marked[pos]) return Result::repeat;
    marked[pos] = true;
    if (!ship[pos]) return Result::miss;
    int& left = remaining[ship[pos] - 1];
    --left;
    if (--decks == 0) return Result::win;
    return left ? Result::hit : Result::sunk;
}

char Board::symbol(int pos, bool own) const {
    if (pos < 0 || pos >= cells) throw std::out_of_range("Координата");
    if (marked[pos]) return ship[pos] ? 'X' : 'o';
    return own && ship[pos] ? '#' : '.';
}

std::string render(const Board& own, const Board& opponent) {
    std::ostringstream out;
    out << "   Ваше поле                 Поле соперника\n"
        << "   A B C D E F G H I J       A B C D E F G H I J\n";
    for (int row = 0; row < side; ++row) {
        for (const Board* b : {&own, &opponent}) {
            if (b == &opponent) out << "    ";
            out << std::setw(2) << row + 1;
            for (int x = 0; x < side; ++x)
                out << ' ' << b->symbol(row * side + x, b == &own);
        }
        out << '\n';
    }
    out << "# корабль    X попадание    o промах    . нет отметки";
    return out.str();
}
