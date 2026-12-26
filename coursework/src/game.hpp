#pragma once

#include <array>
#include <random>
#include <string>

constexpr int side = 10;
constexpr int cells = side * side;
constexpr std::array<int, 10> fleet = {4, 3, 3, 2, 2, 2, 1, 1, 1, 1};

enum class Result { repeat, miss, hit, sunk, win };

int coordinate(const std::string& text);
bool valid_name(const std::string& name);

class Board {
    std::array<unsigned char, cells> ship{};
    std::array<bool, cells> marked{};
    std::array<int, fleet.size()> remaining = fleet;
    int decks = 20;

    bool fits(int pos, int step, int length) const;
    bool place(std::mt19937& rng, size_t index);

public:
    explicit Board(std::mt19937& rng);
    Result fire(int pos);
    char symbol(int pos, bool own) const;
};

std::string render(const Board& own, const Board& opponent);
