#pragma once

#include "Companion.h"
#include <filesystem>
#include <vector>
#include <cstdint>

struct GameRomInfo {
    std::string name;
    bool us = false;
};

class GameExtractor {
public:
    std::optional<GameRomInfo> ValidateChecksum() const;
    bool SelectGameFromUI();
    bool GenerateOTR() const;
private:
    fs::path mGamePath;
    std::vector<uint8_t> mGameData;
};
