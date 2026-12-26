#include "game.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>

void check(bool condition) {
    if (!condition) throw std::runtime_error("Нарушен инвариант игры");
}

void check_fleet(Board b) {
    std::vector<int> lengths;
    std::vector<int> occupied;
    auto deck = [&](int p) { return b.symbol(p, true) == '#'; };
    for (int p = 0; p < cells; ++p) {
        check(b.symbol(p, false) == '.');
        if (!deck(p)) {
            check(b.fire(p) == Result::miss);
            check(b.fire(p) == Result::repeat);
            continue;
        }
        occupied.push_back(p);
        if (p >= side && p % side) check(!deck(p - side - 1));
        if (p >= side && p % side != side - 1) check(!deck(p - side + 1));
        if ((p % side && deck(p - 1)) || (p >= side && deck(p - side))) continue;
        int step = p % side != side - 1 && deck(p + 1) ? 1 : side;
        int length = 1;
        for (int j = p + step; j < cells && (step == side || j % side) && deck(j); j += step)
            ++length;
        lengths.push_back(length);
    }
    std::sort(lengths.rbegin(), lengths.rend());
    check(std::equal(lengths.begin(), lengths.end(), fleet.begin(), fleet.end()));
    check(occupied.size() == 20);
    int sunk = 0;
    for (int p : occupied) {
        auto r = b.fire(p);
        if (p == occupied.back()) check(r == Result::win);
        else check(r == Result::sunk || r == Result::hit);
        if (r == Result::sunk) ++sunk;
        check(b.symbol(p, false) == 'X');
        check(b.fire(p) == Result::repeat);
    }
    check(sunk == 9);
}

int main() {
    try {
        check(coordinate("A1") == 0 && coordinate("j10") == 99 && coordinate("B9") == 81);
        for (auto invalid : {"", "a0", "a01", "A11", "K1", "A-1", "A1b", "1A"})
            check(coordinate(invalid) < 0);
        check(valid_name("MAI_2-5") && !valid_name("") && !valid_name("../room"));
        std::mt19937 rng(2026);
        for (int i = 0; i < 1000; ++i) check_fleet(Board(rng));
        std::cout << "PASS 1000 boards, fleet composition, visibility, shots, coordinates\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "game_test: " << e.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "game_test: неизвестная ошибка\n";
        return 1;
    }
}
