#pragma once

#include <cstdint>
#include <map>
#include <string>

struct Score {
    uint64_t wins = 0, losses = 0;
};

class Scores {
    std::map<std::string, Score> table;

public:
    Scores();
    Score lookup(const std::string& name) const;
    void record(const std::string& winner, const std::string& loser);
};
