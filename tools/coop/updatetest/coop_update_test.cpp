// Tests and command modes for the in-game update center (#358 follow-up), driven by tools/coop/update_center_test.py.
// No network of its own: the Python test starts a local HTTP server and calls these modes.

#include "port/coop/update/update.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

namespace fs = std::filesystem;

fs::path P(const std::string& text) {
#if defined(_WIN32)
    return fs::path(std::u8string(text.begin(), text.end()));
#else
    return fs::path(text);
#endif
}

const char* StateName(CoopUpdate::State state) {
    switch (state) {
        case CoopUpdate::State::Idle:
            return "Idle";
        case CoopUpdate::State::Checking:
            return "Checking";
        case CoopUpdate::State::UpdateAvailable:
            return "UpdateAvailable";
        case CoopUpdate::State::UpToDate:
            return "UpToDate";
        case CoopUpdate::State::Downloading:
            return "Downloading";
        case CoopUpdate::State::Verifying:
            return "Verifying";
        case CoopUpdate::State::Extracting:
            return "Extracting";
        case CoopUpdate::State::ReadyToInstall:
            return "ReadyToInstall";
        case CoopUpdate::State::Error:
            return "Error";
        case CoopUpdate::State::Unsupported:
            return "Unsupported";
    }
    return "Unknown";
}

nlohmann::json StatusJson(const CoopUpdate::Status& status) {
    nlohmann::json json;
    json["state"] = StateName(status.state);
    json["message"] = status.message;
    json["error"] = status.error;
    json["currentTag"] = status.currentTag;
    json["currentBuildId"] = status.currentBuildId;
    json["currentLabel"] = status.currentLabel;
    json["latestTag"] = status.latestTag;
    json["releaseNotes"] = status.releaseNotes;
    json["releasePageUrl"] = status.releasePageUrl;
    json["assetName"] = status.assetName;
    json["assetUrl"] = status.assetUrl;
    json["sumsUrl"] = status.sumsUrl;
    json["stagingRoot"] = status.stagingRoot;
    json["progress"] = status.progress;
    json["progressKnown"] = status.progressKnown;
    json["updateAvailable"] = status.updateAvailable;
    return json;
}

bool WriteJson(const std::string& path, const nlohmann::json& json) {
    std::ofstream out(P(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << json.dump(2) << "\n";
    return static_cast<bool>(out);
}

bool WriteText(const fs::path& path, const std::string& text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << text;
    return static_cast<bool>(out);
}

std::string ReadText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

int Fail(const std::string& what) {
    std::cout << "coop_update_test: FAIL " << what << "\n";
    return 1;
}

int Selftest() {
    // Version tags and order.
    const CoopUpdate::TagVersion alpha1 = CoopUpdate::ParseTag("v0.1.0-coop-alpha1");
    const CoopUpdate::TagVersion beta1 = CoopUpdate::ParseTag("v0.1.0-coop-beta1");
    const CoopUpdate::TagVersion rc1 = CoopUpdate::ParseTag("v0.1.0-coop-rc1");
    const CoopUpdate::TagVersion final1 = CoopUpdate::ParseTag("v0.1.0-coop");
    const CoopUpdate::TagVersion next = CoopUpdate::ParseTag("v0.2.0-coop-alpha1");
    if (!alpha1.valid || !beta1.valid || !rc1.valid || !final1.valid || !next.valid) {
        return Fail("a valid tag did not parse");
    }
    if (alpha1.stage != 0 || alpha1.number != 1 || final1.stage != 3 || CoopUpdate::IsPrerelease("v0.1.0-coop") ||
        !CoopUpdate::IsPrerelease("v0.1.0-coop-rc2")) {
        return Fail("tag fields or prerelease flag wrong");
    }
    if (!(CoopUpdate::CompareTags(alpha1, beta1) < 0) || !(CoopUpdate::CompareTags(beta1, rc1) < 0) ||
        !(CoopUpdate::CompareTags(rc1, final1) < 0) || !(CoopUpdate::CompareTags(final1, next) < 0)) {
        return Fail("tag order wrong");
    }
    for (const char* bad : { "v0.1-coop", "v0.1.0-coop-final", "v1234567.0.0-coop", "0.1.0-coop", "v0.1.0-coop-rc" }) {
        if (CoopUpdate::ParseTag(bad).valid) {
            return Fail(std::string("bad tag parsed: ") + bad);
        }
    }

    // SHA-256 known answer.
    if (CoopUpdate::Sha256Hex("abc") != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") {
        return Fail("SHA-256 of abc wrong");
    }

    std::error_code ec;
    const fs::path work = fs::temp_directory_path(ec) / ("starship-coop-utest-" + std::to_string(std::rand()));
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);
    if (ec) {
        return Fail("cannot make test folder");
    }

    // Version file parsing and fallback.
    const fs::path versionDir = work / "version";
    WriteText(versionDir / "version.txt", "build_id=abc123\nrelease_tag=v0.1.0-coop-alpha1\nplatform=windows-x64\n");
    std::string buildId;
    std::string tag;
    std::string platform;
    std::string error;
    if (!CoopUpdate::ReadLocalVersion((versionDir).string(), "", "", &buildId, &tag, &platform, &error) ||
        buildId != "abc123" || tag != "v0.1.0-coop-alpha1" || platform != "windows-x64") {
        return Fail("version.txt read wrong: " + error);
    }
    WriteText(versionDir / "version.txt", "build_id=abc123\nrelease_tag=v9.9\nplatform=windows-x64\n");
    if (CoopUpdate::ReadLocalVersion((versionDir).string(), "", "", &buildId, &tag, &platform, &error) ||
        error.find("invalid release_tag") == std::string::npos) {
        return Fail("bad release_tag was accepted");
    }
    if (!CoopUpdate::ReadLocalVersion((work / "missing").string(), "fallback", "", &buildId, &tag, &platform,
                                      &error) ||
        buildId != "fallback" || !tag.empty() || platform != CoopUpdate::PlatformName()) {
        return Fail("missing version.txt fallback wrong");
    }
    if (CoopUpdate::FormatCurrentLabel("abc123", "") != "test build abc123" ||
        CoopUpdate::FormatCurrentLabel("abc123", "v0.1.0-coop") != "v0.1.0-coop") {
        return Fail("current label wrong");
    }

    // Apply keeps other files and replaces package files.
    const fs::path package = work / "package";
    const fs::path install = work / "install";
    WriteText(package / "a.txt", "new a\n");
    WriteText(package / "assets" / "x.yaml", "new x\n");
    WriteText(install / "a.txt", "old a\n");
    WriteText(install / "user.txt", "keep me\n");
    if (!CoopUpdate::ApplyStaged(package.string(), install.string(), &error)) {
        return Fail("ApplyStaged failed: " + error);
    }
    if (ReadText(install / "a.txt") != "new a\n" || ReadText(install / "assets" / "x.yaml") != "new x\n" ||
        ReadText(install / "user.txt") != "keep me\n") {
        return Fail("ApplyStaged wrote wrong files");
    }
    for (const auto& entry : fs::recursive_directory_iterator(install)) {
        if (entry.path().filename().string().find(".update-tmp") != std::string::npos) {
            return Fail("ApplyStaged left a temporary file");
        }
    }

    // Rollback puts replaced files back and removes new files when a later file cannot be written.
    const fs::path package2 = work / "package2";
    const fs::path install2 = work / "install2";
    WriteText(package2 / "a.txt", "new a\n");
    WriteText(package2 / "b.txt", "new b\n");
    WriteText(package2 / "zdir", "file over a directory\n");
    WriteText(install2 / "a.txt", "old a\n");
    WriteText(install2 / "b.txt", "old b\n");
    WriteText(install2 / "zdir" / "keep.txt", "keep\n");
    if (CoopUpdate::ApplyStaged(package2.string(), install2.string(), &error)) {
        return Fail("ApplyStaged accepted a file over a directory");
    }
    if (error.find("cannot replace directory") == std::string::npos) {
        return Fail("rollback error wrong: " + error);
    }
    if (ReadText(install2 / "a.txt") != "old a\n" || ReadText(install2 / "b.txt") != "old b\n" ||
        ReadText(install2 / "zdir" / "keep.txt") != "keep\n") {
        return Fail("rollback did not restore files");
    }
    for (const auto& entry : fs::recursive_directory_iterator(install2)) {
        if (entry.path().filename().string().find(".update-tmp") != std::string::npos) {
            return Fail("rollback left a temporary file");
        }
    }

    // Last helper result is read and removed.
    WriteText(install / "update-result.txt", "ok v0.2.0-coop-alpha2\n");
    const std::string result = CoopUpdate::TakeLastResult(install.string());
    if (result != "ok v0.2.0-coop-alpha2" || fs::exists(install / "update-result.txt")) {
        return Fail("TakeLastResult wrong");
    }

    fs::remove_all(work, ec);
    std::cout << "coop_update_test: PASS\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    int helperCode = 1;
    if (CoopUpdate::RunHelperIfRequested(argc, argv, &helperCode)) {
        return helperCode;
    }
    if (argc > 0) {
        std::string name = fs::path(argv[0]).filename().string();
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name == "starship" || name == "starship.exe") {
            // A package executable made by update_center_test.py writes a marker and exits, to check the restart path.
            std::error_code ec;
            WriteText(fs::current_path(ec) / "restart-marker.txt", "restarted\n");
            return 0;
        }
    }
    if (argc < 2 || std::string(argv[1]) == "selftest") {
        return Selftest();
    }
    const std::string mode = argv[1];
    if (mode == "check" && argc >= 6) {
        const CoopUpdate::Status status = CoopUpdate::CheckForUpdate(argv[3], argv[4], "", "", argv[2], 10);
        return WriteJson(argv[5], StatusJson(status)) ? 0 : 1;
    }
    if (mode == "download" && argc >= 7) {
        const CoopUpdate::Status checked = CoopUpdate::CheckForUpdate(argv[3], argv[4], "", "", argv[2], 10);
        CoopUpdate::Status status = checked;
        if (checked.state == CoopUpdate::State::UpdateAvailable) {
            const int cancelAfterMs = argc >= 8 ? std::atoi(argv[7]) : 0;
            const auto started = std::chrono::steady_clock::now();
            std::function<bool()> cancelled;
            if (cancelAfterMs > 0) {
                cancelled = [started, cancelAfterMs]() {
                    if (cancelAfterMs <= 1) {
                        return true;
                    }
                    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                               started)
                               .count() >= cancelAfterMs;
                };
            }
            status = CoopUpdate::DownloadAndStage(checked, argv[4], argv[5], 10, {}, {}, cancelled);
        }
        return WriteJson(argv[6], StatusJson(status)) ? 0 : 1;
    }
    if (mode == "apply" && argc >= 5) {
        std::string error;
        const bool ok = CoopUpdate::ApplyStaged(argv[2], argv[3], &error);
        nlohmann::json json;
        json["ok"] = ok;
        json["error"] = error;
        return WriteJson(argv[4], json) ? 0 : 1;
    }
    if (mode == "helper" && argc >= 5) {
        std::vector<std::string> args = { argv[0], "--apply-update", argv[2], argv[3], "0", argv[4] };
        std::vector<char*> helperArgv;
        for (std::string& arg : args) {
            helperArgv.push_back(arg.data());
        }
        helperArgv.push_back(nullptr);
        if (!CoopUpdate::RunHelperIfRequested(static_cast<int>(helperArgv.size()) - 1, helperArgv.data(), &helperCode)) {
            return 1;
        }
        return helperCode;
    }
    if (mode == "take-result" && argc >= 4) {
        nlohmann::json json;
        json["result"] = CoopUpdate::TakeLastResult(argv[2]);
        return WriteJson(argv[3], json) ? 0 : 1;
    }
    if (mode == "center-guard" && argc >= 4) {
        const std::string install = std::string(argv[2]) == "-" ? CoopUpdate::InstallDir() : argv[2];
        CoopUpdate::Center center;
        center.Init(install, "", "");
        center.SetSessionActive(true);
        center.CheckAsync();
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        const CoopUpdate::Status blocked = center.GetStatus();
        center.DownloadAsync();
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        const CoopUpdate::Status blockedDownload = center.GetStatus();
        std::string spawnError;
        const bool spawned = center.SpawnInstaller(false, &spawnError);
        center.SetSessionActive(false);
        center.CheckAsync();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        CoopUpdate::Status unblocked = center.GetStatus();
        while (unblocked.state == CoopUpdate::State::Checking && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            unblocked = center.GetStatus();
        }
        nlohmann::json json;
        json["blocked"] = StatusJson(blocked);
        json["blockedDownload"] = StatusJson(blockedDownload);
        json["spawned"] = spawned;
        json["spawnError"] = spawnError;
        json["unblocked"] = StatusJson(unblocked);
        center.Shutdown();
        return WriteJson(argv[3], json) ? 0 : 1;
    }
    const bool centerMode = mode == "center-check" || mode == "center-download" || mode == "center-download-install" ||
                            mode == "center-cancel";
    if (centerMode && argc >= 4) {
        const std::string install = std::string(argv[2]) == "-" ? CoopUpdate::InstallDir() : argv[2];
        CoopUpdate::Center center;
        center.Init(install, "", "");
        center.CheckAsync();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        CoopUpdate::Status status = center.GetStatus();
        while (status.state == CoopUpdate::State::Checking && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            status = center.GetStatus();
        }
        if ((mode == "center-download" || mode == "center-download-install" || mode == "center-cancel") &&
            status.state == CoopUpdate::State::UpdateAvailable) {
            center.DownloadAsync();
            if (mode == "center-cancel") {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                center.Cancel();
            }
            const auto downloadDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            status = center.GetStatus();
            while ((status.state == CoopUpdate::State::Downloading || status.state == CoopUpdate::State::Verifying ||
                    status.state == CoopUpdate::State::Extracting) &&
                   std::chrono::steady_clock::now() < downloadDeadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                status = center.GetStatus();
            }
        }
        if (mode == "center-download-install" && status.state == CoopUpdate::State::ReadyToInstall) {
            std::string error;
            if (!center.SpawnInstaller(false, &error)) {
                nlohmann::json json;
                json["ok"] = false;
                json["error"] = error;
                center.Shutdown();
                return WriteJson(argv[3], json) ? 0 : 1;
            }
            status = center.GetStatus();
        }
        center.Shutdown();
        return WriteJson(argv[3], StatusJson(status)) ? 0 : 1;
    }
    std::cout << "coop_update_test: bad arguments\n";
    return 2;
}
