#include "GameExtractor.h"

#include <algorithm>
#include <fstream>

#include "Context.h"
#include "spdlog/spdlog.h"
#include <port/Engine.h>
#if !defined(__IOS__) && !defined(__ANDROID__) && !defined(__SWITCH__)
#include "portable-file-dialogs.h"
#endif

namespace {
// A ROM header ends at 0x40; smaller files cannot be a Star Fox 64 ROM.
constexpr size_t kRomHeaderSize = 0x40;

void SwapByteGroups(std::vector<uint8_t>& data, size_t width) {
    for (size_t i = 0; i + width <= data.size(); i += width) {
        std::reverse(data.begin() + i, data.begin() + i + width);
    }
}

// Torch reads big-endian .z64 data. Convert the other two N64 dump byte orders:
// .v64 swaps each pair of bytes, .n64 reverses each group of four bytes.
void NormalizeRomByteOrder(std::vector<uint8_t>& rom) {
    if (rom.size() < 4) {
        return;
    }

    if (rom[0] == 0x80 && rom[1] == 0x37 && rom[2] == 0x12 && rom[3] == 0x40) {
        return; // .z64
    }
    if (rom[0] == 0x37 && rom[1] == 0x80 && rom[2] == 0x40 && rom[3] == 0x12 && rom.size() % 2 == 0) {
        SwapByteGroups(rom, 2); // .v64
        return;
    }
    if (rom[0] == 0x40 && rom[1] == 0x12 && rom[2] == 0x37 && rom[3] == 0x80 && rom.size() % 4 == 0) {
        SwapByteGroups(rom, 4); // .n64
    }
}
} // namespace

std::unordered_map<std::string, std::string> mGameList = {
    { "d8b1088520f7c5f81433292a9258c1184afa1457", "Star Fox 64 (U) (V1.0)" },
    { "63b69f0ef36306257481afc250f9bc304c7162b2", "Star Fox 64 (U) (V1.0) (Uncompressed)" },
    { "09f0d105f476b00efa5303a3ebc42e60a7753b7a", "Star Fox 64 (U) (V1.1)" },
    { "f7475fb11e7e6830f82883412638e8390791ab87", "Star Fox 64 (U) (V1.1) (Uncompressed)" },
    { "9bd71afbecf4d0a43146e4e7a893395e19bf3220", "Star Fox 64 (J) (V1.0)" },
    { "d064229a32cc05ab85e2381ce07744eb3ffaf530", "Star Fox 64 (J) (V1.0) (Uncompressed)" },
    { "05b307b8804f992af1a1e2fbafbd588501fdf799", "Star Fox 64 (E) (V1.0)" },
    { "09f5d5c14219fc77a36c5a6ad5e63f7abd8b3385", "Star Fox 64 (E) (V1.0) (Uncompressed)" },
    { "e6dad7523ff8f83fad6fbdb59d472b4f76340c2b", "Star Fox 64 (E) (V1.0) (Spanish Romhack)" },
    { "c8a10699dea52f4bb2e2311935c1376dfb352e7a", "Star Fox 64 (C) (V1.1)" },
    { "3a05aba5549fa71e8b16a0c6e2c8481b070818a9", "Star Fox 64 (C) (V1.1) (Uncompressed)" },
};

bool GameExtractor::SelectGameFromUI() {
#if !defined(__IOS__) && !defined(__ANDROID__) && !defined(__SWITCH__)
    try {
        auto selection = pfd::open_file("Select your Star Fox 64 ROM", ".",
                                        { "N64 ROM files (*.z64, *.n64, *.v64)", "*.z64 *.n64 *.v64", "All files", "*" })
                             .result();

        if (selection.empty()) {
            return false;
        }

        this->mGamePath = selection[0];
    } catch (const std::exception& e) {
        SPDLOG_ERROR("Could not open the ROM file dialog: {}", e.what());
        return false;
    }
#else
    this->mGamePath = Ship::Context::GetPathRelativeToAppDirectory("baserom.us.rev1.z64");
#endif

    std::ifstream file(this->mGamePath, std::ios::binary);
    if (!file) {
        SPDLOG_ERROR("Could not open ROM file: {}", this->mGamePath.string());
        return false;
    }
    this->mGameData = std::vector<uint8_t>(std::istreambuf_iterator(file), {});
    file.close();

    NormalizeRomByteOrder(this->mGameData);
    return true;
}

std::optional<GameRomInfo> GameExtractor::ValidateChecksum() const {
    if (this->mGameData.size() < kRomHeaderSize) {
        return std::nullopt;
    }

    try {
        N64::Cartridge rom(this->mGameData);
        rom.Initialize();

        const auto found = mGameList.find(rom.GetHash());
        if (found == mGameList.end()) {
            return std::nullopt;
        }
        return GameRomInfo{ found->second, found->second.find("(U)") != std::string::npos };
    } catch (const std::exception& e) {
        SPDLOG_ERROR("Could not read ROM header: {}", e.what());
        return std::nullopt;
    }
}

bool GameExtractor::GenerateOTR() const {
    const std::string assets_path = Ship::Context::GetAppBundlePath();
    const std::string game_path = GameEngine::GetGameFolder();

    Companion::Instance = new Companion(this->mGameData, ArchiveType::O2R, false, assets_path, game_path);

    try {
        Companion::Instance->Init(ExportType::Binary);
    } catch (const std::exception& e) {
        SPDLOG_ERROR("Could not make game data from the ROM: {}", e.what());
        return false;
    } catch (...) {
        SPDLOG_ERROR("Could not make game data from the ROM");
        return false;
    }

    const std::string output = Companion::Instance->GetOutputPath();
    std::error_code ec;
    if (output.empty() || !fs::exists(output, ec) || fs::file_size(output, ec) == 0) {
        SPDLOG_ERROR("Game data extraction made no output file (path: {})", output.empty() ? "none" : output);
        return false;
    }
    return true;
}
