#pragma once

#if defined(COOP_IN_GAME_UPDATE)

#include <filesystem>
#include <string>

namespace CoopUpdate {

inline std::filesystem::path PathFromUtf8(const std::string& text) {
#if defined(_WIN32)
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
#else
    return std::filesystem::path(text);
#endif
}

inline std::string PathToUtf8(const std::filesystem::path& path) {
#if defined(_WIN32)
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
#else
    return path.string();
#endif
}

// Unpacks a release archive into stagingDir, refusing unsafe paths, links and devices. Returns the single top-level
// package folder in rootOut.
bool ExtractArchive(const std::string& archivePath, const std::string& platform, const std::string& stagingDir,
                    std::string* rootOut, std::string* error);

bool Sha256FileInternal(const std::string& path, std::string* hex, std::string* error);
std::string Sha256HexInternal(const std::string& data);

} // namespace CoopUpdate

#endif
