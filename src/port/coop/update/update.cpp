#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "update.h"
#include "update_internal.h"

#if defined(COOP_IN_GAME_UPDATE)

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace CoopUpdate {
namespace {

namespace fs = std::filesystem;

const char* const kDefaultApiUrl = "https://api.github.com/repos/Clodmony/starship-coop/releases?per_page=20";
const char* const kDefaultReleasesUrl = "https://github.com/Clodmony/starship-coop/releases";
const char* const kResultFileName = "update-result.txt";

std::string Trim(const std::string& text) {
    size_t first = 0;
    while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first])) != 0) {
        ++first;
    }
    size_t last = text.size();
    while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1])) != 0) {
        --last;
    }
    return text.substr(first, last - first);
}

bool StartsWith(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

#if defined(_WIN32)
std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) {
        return {};
    }
    std::string text(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), text.data(), length, nullptr, nullptr);
    return text;
}
#endif

std::string GetEnvUtf8(const char* name) {
#if defined(_WIN32)
    const std::wstring wideName = Utf8ToWide(name);
    const DWORD size = GetEnvironmentVariableW(wideName.c_str(), nullptr, 0);
    if (size == 0) {
        return {};
    }
    std::wstring value(size, L'\0');
    const DWORD got = GetEnvironmentVariableW(wideName.c_str(), value.data(), size);
    if (got == 0 || got >= size) {
        return {};
    }
    value.resize(got);
    return WideToUtf8(value);
#else
    const char* value = std::getenv(name);
    return value != nullptr ? value : "";
#endif
}

long CurrentPid() {
#if defined(_WIN32)
    return static_cast<long>(GetCurrentProcessId());
#else
    return static_cast<long>(getpid());
#endif
}

std::atomic<uint64_t> gCounter{ 0 };

std::string UniqueSuffix() {
    const uint64_t count = ++gCounter;
    const uint64_t ticks = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    return std::to_string(CurrentPid()) + "-" + std::to_string(count) + "-" + std::to_string(ticks);
}

std::string PlatformExe(const std::string& platform) {
    if (platform == "linux-x64") {
        return "Starship";
    }
    return "Starship.exe";
}

bool PlatformSupported(const std::string& platform) {
    return platform == "windows-x64" || platform == "linux-x64";
}

void SleepMs(int milliseconds) {
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

bool ProcessAlive(long pid) {
    if (pid <= 0) {
        return false;
    }
#if defined(_WIN32)
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(handle, &code) != 0 && code == STILL_ACTIVE;
    CloseHandle(handle);
    return alive;
#else
    std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
    if (!stat) {
        return false;
    }
    std::string line;
    std::getline(stat, line);
    const size_t close = line.rfind(')');
    if (close == std::string::npos || close + 2 >= line.size()) {
        return true;
    }
    const char state = line[close + 2];
    return state != 'Z' && state != 'X';
#endif
}

bool ReplaceFileAtomic(const fs::path& source, const fs::path& target, std::string* error) {
#if defined(_WIN32)
    if (MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
        return true;
    }
    if (error != nullptr) {
        *error = "system error " + std::to_string(GetLastError());
    }
    return false;
#else
    if (::rename(source.c_str(), target.c_str()) == 0) {
        return true;
    }
    if (error != nullptr) {
        *error = std::strerror(errno);
    }
    return false;
#endif
}

bool WriteTextFile(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return false;
    }
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    file.flush();
    return static_cast<bool>(file);
}

bool ReadTextFile(const fs::path& path, std::string* text, std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (error != nullptr) {
            *error = "cannot open " + PathToUtf8(path);
        }
        return false;
    }
    std::ostringstream stream;
    stream << file.rdbuf();
    if (file.bad()) {
        if (error != nullptr) {
            *error = "cannot read " + PathToUtf8(path);
        }
        return false;
    }
    *text = stream.str();
    return true;
}

void WriteResult(const std::string& installDir, const std::string& message) {
    const fs::path folder = PathFromUtf8(installDir);
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        return;
    }
    const fs::path path = folder / kResultFileName;
    const fs::path temporary = folder / (std::string(kResultFileName) + ".tmp");
    if (!WriteTextFile(temporary, message + "\n")) {
        return;
    }
    std::string ignored;
    if (!ReplaceFileAtomic(temporary, path, &ignored)) {
        fs::remove(temporary, ec);
    }
}

bool WaitForProcessExit(long pid, int timeoutSeconds) {
    if (pid <= 0) {
        return true;
    }
#if defined(_WIN32)
    HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return true; // already gone, or not ours to wait on
    }
    const DWORD wait = WaitForSingleObject(handle, static_cast<DWORD>(timeoutSeconds) * 1000u);
    CloseHandle(handle);
    if (wait != WAIT_OBJECT_0) {
        return false;
    }
    SleepMs(300);
    return true;
#else
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSeconds);
    while (ProcessAlive(pid)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        SleepMs(100);
    }
    SleepMs(300);
    return true;
#endif
}

bool LaunchGame(const std::string& installDir, std::string* error) {
    const fs::path install = PathFromUtf8(installDir);
    const fs::path exe = install / PlatformExe(PlatformName());
    std::error_code ec;
    if (!fs::is_regular_file(exe, ec)) {
        if (error != nullptr) {
            *error = "cannot find " + PathToUtf8(exe);
        }
        return false;
    }
#if defined(_WIN32)
    std::wstring command = L"\"" + exe.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, install.c_str(), &startup,
                       &process) == 0) {
        if (error != nullptr) {
            *error = "cannot start the game (system error " + std::to_string(GetLastError()) + ")";
        }
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#else
    const std::string exeText = PathToUtf8(exe);
    const std::string installText = installDir;
    const pid_t child = fork();
    if (child < 0) {
        if (error != nullptr) {
            *error = "cannot start the game: " + std::string(std::strerror(errno));
        }
        return false;
    }
    if (child == 0) {
        setsid();
        if (chdir(installText.c_str()) != 0) {
            _exit(127);
        }
        const int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                close(devnull);
            }
        }
        execl(exeText.c_str(), exeText.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    return true;
#endif
}

void RemoveStagingBase(const std::string& stagingRoot) {
    if (stagingRoot.empty()) {
        return;
    }
    std::error_code ec;
    const fs::path root = PathFromUtf8(stagingRoot);
    const fs::path unpacked = root.parent_path();
    const fs::path tempBase = unpacked.parent_path();
    if (tempBase.filename().string().rfind("starship-coop-update-", 0) == 0) {
        fs::remove_all(tempBase, ec);
    }
}

void CleanupOwnHelperDir() {
#if !defined(_WIN32)
    std::error_code ec;
    const fs::path dir = PathFromUtf8(CurrentExePath()).parent_path();
    if (dir.filename().string().rfind("starship-coop-helper-", 0) == 0) {
        fs::remove_all(dir, ec);
    }
#endif
}

// ----- HTTP -----

std::once_flag gCurlOnce;

void EnsureCurl() {
    std::call_once(gCurlOnce, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

struct WriteContext {
    FILE* file = nullptr;
    std::string* text = nullptr;
    bool writeError = false;
};

size_t WriteCallback(char* data, size_t size, size_t count, void* user) {
    const size_t bytes = size * count;
    WriteContext* context = static_cast<WriteContext*>(user);
    if (context->file != nullptr) {
        if (std::fwrite(data, 1, bytes, context->file) != bytes) {
            context->writeError = true;
            return 0;
        }
    } else if (context->text != nullptr) {
        context->text->append(data, bytes);
    }
    return bytes;
}

struct ProgressContext {
    const std::function<void(double)>* progress = nullptr;
    const std::function<bool()>* cancelled = nullptr;
    double base = 0.0;
    double span = 1.0;
};

int ProgressCallback(void* user, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
    ProgressContext* context = static_cast<ProgressContext*>(user);
    if (context->cancelled != nullptr && *context->cancelled && (*context->cancelled)()) {
        return 1;
    }
    if (context->progress != nullptr && *context->progress && dltotal > 0 && dlnow >= 0) {
        double ratio = static_cast<double>(dlnow) / static_cast<double>(dltotal);
        ratio = std::clamp(ratio, 0.0, 1.0);
        (*context->progress)(context->base + context->span * ratio);
    }
    return 0;
}

bool HttpGet(const std::string& url, int timeoutSeconds, FILE* file, std::string* text,
             const std::function<void(double)>& progress, double progressBase, double progressSpan,
             const std::function<bool()>& cancelled, std::string* error) {
    EnsureCurl();
    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        *error = "cannot read " + url + ": cannot start network";
        return false;
    }
    WriteContext writeContext;
    writeContext.file = file;
    writeContext.text = text;
    ProgressContext progressContext;
    progressContext.progress = &progress;
    progressContext.cancelled = &cancelled;
    progressContext.base = progressBase;
    progressContext.span = progressSpan;
    char errorBuffer[CURL_ERROR_SIZE] = { 0 };

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Starship-CoOp-Updater/1");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(std::min(20, std::max(1, timeoutSeconds))));
    if (file != nullptr) {
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, static_cast<long>(std::max(1, timeoutSeconds)));
    } else {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(std::max(1, timeoutSeconds)));
    }
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
#endif
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorBuffer);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &writeContext);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, ProgressCallback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progressContext);

    const CURLcode result = curl_easy_perform(curl);
    long responseCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCode);
    const std::string curlError = errorBuffer[0] != '\0' ? errorBuffer : curl_easy_strerror(result);
    curl_easy_cleanup(curl);

    if (result != CURLE_OK) {
        if (result == CURLE_ABORTED_BY_CALLBACK && cancelled && cancelled()) {
            *error = "cancelled";
        } else if (writeContext.writeError) {
            *error = "cannot write " + url;
        } else {
            *error = "cannot read " + url + ": " + curlError;
        }
        return false;
    }
    if (writeContext.writeError) {
        *error = "cannot write " + url;
        return false;
    }
    if (responseCode < 200 || responseCode >= 300) {
        *error = "cannot read " + url + ": HTTP " + std::to_string(responseCode);
        return false;
    }
    if (file != nullptr && std::fflush(file) != 0) {
        *error = "cannot write " + url + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

FILE* OpenFileForWrite(const fs::path& path) {
#if defined(_WIN32)
    return _wfopen(path.c_str(), L"wb");
#else
    return std::fopen(path.c_str(), "wb");
#endif
}

// ----- version files and checksums -----

bool ParseVersionText(const std::string& text, const std::string& sourcePath, std::string* buildId,
                      std::string* releaseTag, std::string* platform, std::string* error) {
    std::map<std::string, std::string> fields;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::string left = Trim(line);
        if (left.empty() || left[0] == '#') {
            continue;
        }
        const size_t equals = line.find('=');
        if (equals == std::string::npos) {
            continue;
        }
        fields[Trim(line.substr(0, equals))] = Trim(line.substr(equals + 1));
    }
    const auto get = [&](const char* key) {
        const auto found = fields.find(key);
        return found == fields.end() ? std::string() : found->second;
    };
    *buildId = get("build_id");
    *releaseTag = get("release_tag");
    *platform = get("platform");
    if (buildId->empty()) {
        *error = sourcePath + " has no build_id";
        return false;
    }
    if (!releaseTag->empty() && !ParseTag(*releaseTag).valid) {
        *error = sourcePath + " has an invalid release_tag '" + *releaseTag + "'";
        return false;
    }
    if (!PlatformSupported(*platform)) {
        *error = sourcePath + " has an invalid platform '" + *platform + "'";
        return false;
    }
    return true;
}

bool VerifyExtracted(const fs::path& root, const std::string& platform, const std::string& releaseTag,
                     const std::string& assetName, std::string* error) {
    std::string buildId;
    std::string tag;
    std::string packagePlatform;
    std::string versionError;
    const fs::path versionPath = root / "version.txt";
    std::string text;
    if (!ReadTextFile(versionPath, &text, &versionError)) {
        *error = versionError;
        return false;
    }
    if (!ParseVersionText(text, PathToUtf8(versionPath), &buildId, &tag, &packagePlatform, &versionError)) {
        *error = versionError;
        return false;
    }
    if (tag != releaseTag) {
        *error = "package version.txt says release '" + (tag.empty() ? std::string("none") : tag) + "', expected '" +
                 releaseTag + "'";
        return false;
    }
    if (packagePlatform != platform) {
        *error = "package version.txt says platform '" + packagePlatform + "', expected '" + platform + "'";
        return false;
    }
    if (assetName.find("-" + buildId + "-" + platform) == std::string::npos) {
        *error = "package build '" + buildId + "' does not match asset '" + assetName + "'";
        return false;
    }
    std::error_code ec;
    const std::string exe = PlatformExe(platform);
    if (!fs::is_regular_file(root / exe, ec)) {
        *error = "package has no " + exe + " executable";
        return false;
    }
    if (!fs::is_regular_file(root / "README.txt", ec)) {
        *error = "package has no README.txt";
        return false;
    }
    return true;
}

bool ParseChecksums(const std::string& text, std::map<std::string, std::string>* sums, std::string* error) {
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (Trim(line).empty()) {
            continue;
        }
        bool valid = line.size() >= 66;
        for (size_t i = 0; valid && i < 64; ++i) {
            if (std::isxdigit(static_cast<unsigned char>(line[i])) == 0) {
                valid = false;
            }
        }
        if (!valid || std::isspace(static_cast<unsigned char>(line[64])) == 0) {
            *error = "SHA256SUMS.txt has an invalid checksum line: '" + line.substr(0, 80) + "'";
            return false;
        }
        size_t pos = 64;
        while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos])) != 0) {
            ++pos;
        }
        if (pos < line.size() && line[pos] == '*') {
            ++pos;
        }
        const std::string name = Trim(line.substr(pos));
        if (name.empty()) {
            *error = "SHA256SUMS.txt has an invalid checksum line: '" + line.substr(0, 80) + "'";
            return false;
        }
        std::string digest = line.substr(0, 64);
        for (char& c : digest) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        (*sums)[name] = digest;
    }
    return true;
}

// ----- release choice -----

struct ReleaseChoice {
    std::string tag;
    TagVersion version;
    std::string notes;
    std::string pageUrl;
    std::string assetName;
    std::string assetUrl;
    std::string sumsUrl;
};

bool ChooseRelease(const nlohmann::json& releases, const std::string& platform, bool allowPrerelease,
                   ReleaseChoice* choice, std::string* error) {
    if (!PlatformSupported(platform)) {
        *error = "unknown platform '" + platform + "': use windows-x64 or linux-x64";
        return false;
    }
    const std::string suffix = platform == "windows-x64" ? "-windows-x64.zip" : "-linux-x64.tar.gz";
    bool found = false;
    for (const nlohmann::json& release : releases) {
        if (!release.is_object()) {
            continue;
        }
        if (release.contains("draft") && release["draft"].is_boolean() && release["draft"].get<bool>()) {
            continue;
        }
        if (!release.contains("tag_name") || !release["tag_name"].is_string()) {
            continue;
        }
        const std::string tag = release["tag_name"].get<std::string>();
        const TagVersion version = ParseTag(tag);
        if (!version.valid || (!allowPrerelease && IsPrerelease(tag))) {
            continue;
        }
        if (!release.contains("assets") || !release["assets"].is_array()) {
            continue;
        }
        std::string assetName;
        std::string assetUrl;
        std::string sumsUrl;
        for (const nlohmann::json& asset : release["assets"]) {
            if (!asset.is_object() || !asset.contains("name") || !asset["name"].is_string()) {
                continue;
            }
            const std::string name = asset["name"].get<std::string>();
            if (!asset.contains("browser_download_url") || !asset["browser_download_url"].is_string()) {
                continue;
            }
            const std::string url = asset["browser_download_url"].get<std::string>();
            if (StartsWith(name, "starship-coop-") && name.size() >= suffix.size() &&
                name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0 &&
                name.find('/') == std::string::npos && name.find('\\') == std::string::npos) {
                assetName = name;
                assetUrl = url;
            } else if (name == "SHA256SUMS.txt") {
                sumsUrl = url;
            }
        }
        if (assetName.empty() || sumsUrl.empty()) {
            continue;
        }
        if (!found || CompareTags(version, choice->version) > 0) {
            found = true;
            choice->tag = tag;
            choice->version = version;
            choice->assetName = assetName;
            choice->assetUrl = assetUrl;
            choice->sumsUrl = sumsUrl;
            choice->notes.clear();
            if (release.contains("body") && release["body"].is_string()) {
                choice->notes = release["body"].get<std::string>();
                std::string normalized;
                normalized.reserve(choice->notes.size());
                for (size_t i = 0; i < choice->notes.size(); ++i) {
                    if (choice->notes[i] == '\r') {
                        if (i + 1 < choice->notes.size() && choice->notes[i + 1] == '\n') {
                            continue;
                        }
                        normalized.push_back('\n');
                    } else {
                        normalized.push_back(choice->notes[i]);
                    }
                }
                choice->notes = normalized;
            }
            choice->pageUrl = DefaultReleasesUrl();
            if (release.contains("html_url") && release["html_url"].is_string()) {
                const std::string page = release["html_url"].get<std::string>();
                if (!page.empty()) {
                    choice->pageUrl = page;
                }
            }
        }
    }
    if (!found) {
        *error = "no published release has a " + platform + " package and SHA256SUMS.txt";
        return false;
    }
    return true;
}

Status CancelledStatus(const Status& checked) {
    Status status = checked;
    status.state = State::UpdateAvailable;
    status.message = "Update cancelled.";
    status.error.clear();
    status.progress = 0.0;
    status.progressKnown = false;
    status.stagingRoot.clear();
    status.busy = false;
    return status;
}

} // namespace

// ----- public version helpers -----

TagVersion ParseTag(const std::string& tag) {
    TagVersion version;
    size_t pos = 0;
    if (tag.empty() || tag[pos] != 'v') {
        return version;
    }
    ++pos;
    const auto parseNumber = [&](int* value) {
        const size_t start = pos;
        long long number = 0;
        while (pos < tag.size() && std::isdigit(static_cast<unsigned char>(tag[pos])) != 0) {
            number = number * 10 + (tag[pos] - '0');
            if (number > 999999) {
                return false;
            }
            ++pos;
        }
        const size_t digits = pos - start;
        if (digits < 1 || digits > 6) {
            return false;
        }
        *value = static_cast<int>(number);
        return true;
    };
    if (!parseNumber(&version.major) || pos >= tag.size() || tag[pos] != '.') {
        return version;
    }
    ++pos;
    if (!parseNumber(&version.minor) || pos >= tag.size() || tag[pos] != '.') {
        return version;
    }
    ++pos;
    if (!parseNumber(&version.patch) || tag.compare(pos, 5, "-coop") != 0) {
        return version;
    }
    pos += 5;
    version.stage = 3;
    version.number = 0;
    if (pos < tag.size()) {
        if (tag[pos] != '-') {
            return version;
        }
        ++pos;
        const size_t start = pos;
        while (pos < tag.size() && std::isalpha(static_cast<unsigned char>(tag[pos])) != 0) {
            ++pos;
        }
        const std::string word = tag.substr(start, pos - start);
        if (word == "alpha") {
            version.stage = 0;
        } else if (word == "beta") {
            version.stage = 1;
        } else if (word == "rc") {
            version.stage = 2;
        } else {
            return version;
        }
        if (!parseNumber(&version.number)) {
            return version;
        }
    }
    if (pos != tag.size()) {
        return version;
    }
    version.valid = true;
    return version;
}

bool IsPrerelease(const std::string& tag) {
    const TagVersion version = ParseTag(tag);
    return version.valid && version.stage < 3;
}

int CompareTags(const TagVersion& a, const TagVersion& b) {
    if (a.major != b.major) {
        return a.major < b.major ? -1 : 1;
    }
    if (a.minor != b.minor) {
        return a.minor < b.minor ? -1 : 1;
    }
    if (a.patch != b.patch) {
        return a.patch < b.patch ? -1 : 1;
    }
    if (a.stage != b.stage) {
        return a.stage < b.stage ? -1 : 1;
    }
    if (a.number != b.number) {
        return a.number < b.number ? -1 : 1;
    }
    return 0;
}

bool Supported() {
    return true;
}

const char* PlatformName() {
#if defined(_WIN32)
    return "windows-x64";
#else
    return "linux-x64";
#endif
}

std::string CurrentExePath() {
#if defined(_WIN32)
    std::wstring buffer(1024, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return {};
        }
        if (length < buffer.size()) {
            buffer.resize(length);
            return WideToUtf8(buffer);
        }
        buffer.resize(buffer.size() * 2);
    }
#else
    std::string buffer(1024, '\0');
    for (;;) {
        const ssize_t length = readlink("/proc/self/exe", buffer.data(), buffer.size());
        if (length < 0) {
            return {};
        }
        if (static_cast<size_t>(length) < buffer.size()) {
            buffer.resize(static_cast<size_t>(length));
            return buffer;
        }
        buffer.resize(buffer.size() * 2);
    }
#endif
}

std::string InstallDir() {
    const std::string overrideDir = GetEnvUtf8("SF64_COOP_UPDATE_INSTALL_DIR");
    if (!overrideDir.empty()) {
        return overrideDir;
    }
    const fs::path exe = PathFromUtf8(CurrentExePath());
    if (exe.empty()) {
        return ".";
    }
    return PathToUtf8(exe.parent_path());
}

std::string ApiUrl() {
    const std::string overrideUrl = GetEnvUtf8("SF64_COOP_UPDATE_API");
    return overrideUrl.empty() ? std::string(kDefaultApiUrl) : overrideUrl;
}

std::string DefaultReleasesUrl() {
    return kDefaultReleasesUrl;
}

bool ReadLocalVersion(const std::string& installDir, const std::string& fallbackBuildId,
                      const std::string& fallbackTag, std::string* buildId, std::string* releaseTag,
                      std::string* platform, std::string* error) {
    const fs::path path = PathFromUtf8(installDir) / "version.txt";
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
        if (!fallbackBuildId.empty()) {
            *buildId = fallbackBuildId;
            *releaseTag = fallbackTag;
            *platform = PlatformName();
            return true;
        }
        *error = PathToUtf8(path) + " not found: run the game from an unpacked package, or set SF64_COOP_UPDATE_INSTALL_DIR";
        return false;
    }
    std::string text;
    std::string readError;
    if (!ReadTextFile(path, &text, &readError)) {
        *error = readError;
        return false;
    }
    return ParseVersionText(text, PathToUtf8(path), buildId, releaseTag, platform, error);
}

std::string FormatCurrentLabel(const std::string& buildId, const std::string& releaseTag) {
    if (!releaseTag.empty()) {
        return releaseTag;
    }
    if (!buildId.empty()) {
        return "test build " + buildId;
    }
    return "unknown build";
}

bool Sha256File(const std::string& path, std::string* hex, std::string* error) {
    return Sha256FileInternal(path, hex, error);
}

std::string Sha256Hex(const std::string& data) {
    return Sha256HexInternal(data);
}

// ----- check -----

Status CheckForUpdate(const std::string& installDir, const std::string& platform, const std::string& fallbackBuildId,
                      const std::string& fallbackTag, const std::string& apiUrl, int timeoutSeconds,
                      const std::function<bool()>& cancelled) {
    Status status;
    std::string buildId;
    std::string tag;
    std::string localPlatform;
    std::string error;
    if (!ReadLocalVersion(installDir, fallbackBuildId, fallbackTag, &buildId, &tag, &localPlatform, &error)) {
        status.state = State::Error;
        status.error = error;
        status.message = "Could not read the game version.";
        return status;
    }
    if (!localPlatform.empty() && localPlatform != platform) {
        status.state = State::Error;
        status.error = "version.txt is for " + localPlatform + ", but this game is " + platform;
        status.message = "Could not read the game version.";
        return status;
    }
    status.currentBuildId = buildId;
    status.currentTag = tag;
    status.currentLabel = FormatCurrentLabel(buildId, tag);
    if (cancelled && cancelled()) {
        status.state = State::Idle;
        status.message = "Check cancelled.";
        return status;
    }
    std::string raw;
    std::string httpError;
    if (!HttpGet(apiUrl, timeoutSeconds, nullptr, &raw, {}, 0.0, 1.0, cancelled, &httpError)) {
        if (cancelled && cancelled()) {
            status.state = State::Idle;
            status.message = "Check cancelled.";
            return status;
        }
        status.state = State::Error;
        status.error = httpError;
        status.message = "Could not check for updates.";
        return status;
    }
    if (cancelled && cancelled()) {
        status.state = State::Idle;
        status.message = "Check cancelled.";
        return status;
    }
    nlohmann::json data;
    try {
        data = nlohmann::json::parse(raw);
    } catch (const std::exception& exception) {
        status.state = State::Error;
        status.error = apiUrl + " did not return JSON: " + exception.what();
        status.message = "Could not check for updates.";
        return status;
    }
    if (!data.is_array()) {
        status.state = State::Error;
        status.error = apiUrl + " did not return a list of releases";
        status.message = "Could not check for updates.";
        return status;
    }
    const bool allowPrerelease = tag.empty() || IsPrerelease(tag);
    ReleaseChoice choice;
    std::string chooseError;
    try {
        if (!ChooseRelease(data, platform, allowPrerelease, &choice, &chooseError)) {
            status.state = State::Error;
            status.error = chooseError;
            status.message = "Could not check for updates.";
            return status;
        }
    } catch (const std::exception& exception) {
        status.state = State::Error;
        status.error = "invalid release data: " + std::string(exception.what());
        status.message = "Could not check for updates.";
        return status;
    }
    status.latestTag = choice.tag;
    status.releaseNotes = choice.notes;
    status.releasePageUrl = choice.pageUrl;
    status.assetName = choice.assetName;
    status.assetUrl = choice.assetUrl;
    status.sumsUrl = choice.sumsUrl;
    if (cancelled && cancelled()) {
        status.state = State::Idle;
        status.message = "Check cancelled.";
        return status;
    }
    const bool newer = tag.empty() || CompareTags(choice.version, ParseTag(tag)) > 0;
    status.updateAvailable = newer;
    status.state = newer ? State::UpdateAvailable : State::UpToDate;
    status.message = newer ? "Update " + choice.tag + " is available." : "You have the newest release (" + choice.tag + ").";
    return status;
}

// ----- download and stage -----

Status DownloadAndStage(const Status& checked, const std::string& platform, const std::string& tempParent,
                        int timeoutSeconds, const std::function<void(double)>& progress,
                        const std::function<void(const char*)>& phase, const std::function<bool()>& cancelled) {
    Status status = checked;
    status.error.clear();
    status.stagingRoot.clear();
    status.progress = 0.0;
    status.progressKnown = false;
    status.busy = false;

    const auto isCancelled = [&]() { return cancelled && cancelled(); };
    const auto fail = [&](const std::string& message, const fs::path& tempBase) {
        Status result = status;
        result.state = State::Error;
        result.error = message;
        result.message = "Could not install the update.";
        result.progressKnown = false;
        if (!tempBase.empty()) {
            std::error_code ec;
            fs::remove_all(tempBase, ec);
        }
        return result;
    };

    if (!PlatformSupported(platform)) {
        return fail("unknown platform '" + platform + "': use windows-x64 or linux-x64", {});
    }
    if (checked.assetName.empty() || checked.assetUrl.empty() || checked.sumsUrl.empty()) {
        return fail("there is no update package to download", {});
    }
    if (isCancelled()) {
        return CancelledStatus(checked);
    }
    if (checked.assetName.find('/') != std::string::npos || checked.assetName.find('\\') != std::string::npos ||
        checked.assetName == "." || checked.assetName == "..") {
        return fail("asset name has an unsafe path: '" + checked.assetName + "'", {});
    }

    std::error_code ec;
    fs::path parent = tempParent.empty() ? fs::temp_directory_path(ec) : PathFromUtf8(tempParent);
    if (parent.empty()) {
        return fail("cannot find the temporary folder: " + ec.message(), {});
    }
    fs::create_directories(parent, ec);
    if (ec) {
        return fail("cannot create the temporary folder: " + ec.message(), {});
    }
    fs::path tempBase;
    for (int attempt = 0; attempt < 20; ++attempt) {
        tempBase = parent / ("starship-coop-update-" + UniqueSuffix());
        ec.clear();
        if (fs::create_directory(tempBase, ec) && !ec) {
            break;
        }
        tempBase.clear();
    }
    if (tempBase.empty()) {
        return fail("cannot create the temporary folder", {});
    }

    if (phase) {
        phase("Downloading package...");
    }
    if (progress) {
        progress(0.02);
    }
    const fs::path archive = tempBase / checked.assetName;
    FILE* archiveFile = OpenFileForWrite(archive);
    if (archiveFile == nullptr) {
        return fail("cannot write " + PathToUtf8(archive) + ": " + std::strerror(errno), tempBase);
    }
    std::string error;
    const bool archiveOk = HttpGet(checked.assetUrl, timeoutSeconds, archiveFile, nullptr, progress, 0.02, 0.63,
                                   cancelled, &error);
    std::fclose(archiveFile);
    if (!archiveOk) {
        if (isCancelled()) {
            fs::remove_all(tempBase, ec);
            return CancelledStatus(checked);
        }
        return fail(error, tempBase);
    }
    if (isCancelled()) {
        fs::remove_all(tempBase, ec);
        return CancelledStatus(checked);
    }

    if (phase) {
        phase("Downloading checksums...");
    }
    if (progress) {
        progress(0.66);
    }
    std::string sumsText;
    if (!HttpGet(checked.sumsUrl, timeoutSeconds, nullptr, &sumsText, progress, 0.66, 0.04, cancelled, &error)) {
        if (isCancelled()) {
            fs::remove_all(tempBase, ec);
            return CancelledStatus(checked);
        }
        return fail(error, tempBase);
    }
    std::map<std::string, std::string> sums;
    if (!ParseChecksums(sumsText, &sums, &error)) {
        return fail(error, tempBase);
    }
    const auto wanted = sums.find(checked.assetName);
    if (wanted == sums.end()) {
        return fail("SHA256SUMS.txt has no line for " + checked.assetName, tempBase);
    }
    if (phase) {
        phase("Checking checksum...");
    }
    if (progress) {
        progress(0.72);
    }
    std::string actual;
    std::string shaError;
    if (!Sha256FileInternal(PathToUtf8(archive), &actual, &shaError)) {
        return fail(shaError, tempBase);
    }
    if (actual != wanted->second) {
        return fail("SHA256 mismatch for " + checked.assetName + ": got " + actual + ", expected " + wanted->second,
                    tempBase);
    }
    if (isCancelled()) {
        fs::remove_all(tempBase, ec);
        return CancelledStatus(checked);
    }

    if (phase) {
        phase("Unpacking update...");
    }
    if (progress) {
        progress(0.78);
    }
    const fs::path unpacked = tempBase / "unpacked";
    std::string packageRoot;
    if (!ExtractArchive(PathToUtf8(archive), platform, PathToUtf8(unpacked), &packageRoot, &error)) {
        return fail(error, tempBase);
    }
    if (isCancelled()) {
        fs::remove_all(tempBase, ec);
        return CancelledStatus(checked);
    }
    if (phase) {
        phase("Checking package...");
    }
    if (progress) {
        progress(0.9);
    }
    if (!VerifyExtracted(PathFromUtf8(packageRoot), platform, checked.latestTag, checked.assetName, &error)) {
        return fail(error, tempBase);
    }
    if (isCancelled()) {
        fs::remove_all(tempBase, ec);
        return CancelledStatus(checked);
    }

    status.state = State::ReadyToInstall;
    status.error.clear();
    status.message = "Update " + checked.latestTag + " is ready to install.";
    status.stagingRoot = packageRoot;
    status.progress = 1.0;
    status.progressKnown = true;
    return status;
}

// ----- apply and helper -----

bool ApplyStaged(const std::string& stagingRoot, const std::string& installDir, std::string* error) {
    const fs::path root = PathFromUtf8(stagingRoot);
    const fs::path install = PathFromUtf8(installDir);
    std::error_code ec;
    if (!fs::is_directory(root, ec) || ec) {
        *error = "update package folder not found: " + stagingRoot;
        return false;
    }
    if (!fs::is_directory(install, ec) || ec) {
        *error = "game folder not found: " + installDir;
        return false;
    }

    const fs::path temp = fs::temp_directory_path(ec);
    if (ec) {
        *error = "cannot find the temporary folder: " + ec.message();
        return false;
    }
    fs::path backup;
    for (int attempt = 0; attempt < 20; ++attempt) {
        backup = temp / ("starship-coop-backup-" + UniqueSuffix());
        ec.clear();
        if (fs::create_directory(backup, ec) && !ec) {
            break;
        }
        backup.clear();
    }
    if (backup.empty()) {
        *error = "cannot create a backup folder";
        return false;
    }

    std::vector<std::pair<fs::path, fs::path>> files;
    fs::recursive_directory_iterator it(root, ec);
    const fs::recursive_directory_iterator end;
    if (ec) {
        fs::remove_all(backup, ec);
        *error = "cannot read update package: " + ec.message();
        return false;
    }
    for (; it != end; it.increment(ec)) {
        if (ec) {
            break;
        }
        std::error_code statusError;
        if (it->is_symlink(statusError) || !it->is_regular_file(statusError)) {
            continue;
        }
        files.emplace_back(it->path(), it->path().lexically_relative(root));
    }
    if (ec) {
        const std::string message = "cannot read update package: " + ec.message();
        std::error_code ignored;
        fs::remove_all(backup, ignored);
        *error = message;
        return false;
    }
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return a.second.generic_string() < b.second.generic_string();
    });

    std::vector<std::pair<fs::path, fs::path>> replaced;
    std::vector<fs::path> created;
    std::vector<fs::path> temporaryFiles;
    bool ok = true;
    std::string failure;

    for (const auto& entry : files) {
        const fs::path& source = entry.first;
        const fs::path relative = entry.second;
        const fs::path target = install / relative;
        const fs::path targetParent = target.parent_path();
        if (!targetParent.empty()) {
            fs::create_directories(targetParent, ec);
            if (ec) {
                failure = "cannot create folder " + PathToUtf8(targetParent) + ": " + ec.message();
                ok = false;
                break;
            }
        }
        const bool exists = fs::exists(target, ec);
        if (ec) {
            failure = "cannot check " + PathToUtf8(target) + ": " + ec.message();
            ok = false;
            break;
        }
        if (exists) {
            if (fs::is_directory(target, ec)) {
                failure = "cannot replace directory " + PathToUtf8(target) + " with a file";
                ok = false;
                break;
            }
            const fs::path saved = backup / relative;
            const fs::path savedParent = saved.parent_path();
            if (!savedParent.empty()) {
                fs::create_directories(savedParent, ec);
                if (ec) {
                    failure = "cannot create backup folder: " + ec.message();
                    ok = false;
                    break;
                }
            }
            fs::copy_file(target, saved, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                failure = "cannot back up " + PathToUtf8(target) + ": " + ec.message();
                ok = false;
                break;
            }
            replaced.emplace_back(target, saved);
        } else {
            created.push_back(target);
        }
        fs::path temporary = target;
        temporary += ".update-tmp";
        fs::copy_file(source, temporary, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            failure = "cannot write " + PathToUtf8(target) + ": " + ec.message();
            ok = false;
            break;
        }
        temporaryFiles.push_back(temporary);
#if !defined(_WIN32)
        const fs::perms sourcePerms = fs::status(source, ec).permissions();
        if (!ec) {
            fs::permissions(temporary, sourcePerms, fs::perm_options::replace, ec);
        }
#endif
        std::string replaceError;
        if (!ReplaceFileAtomic(temporary, target, &replaceError)) {
            failure = "cannot write " + PathToUtf8(target) + ": " + replaceError;
            ok = false;
            break;
        }
    }

    std::string rollbackFailure;
    if (!ok) {
        for (auto itReplaced = replaced.rbegin(); itReplaced != replaced.rend(); ++itReplaced) {
            std::error_code rollbackError;
            fs::copy_file(itReplaced->second, itReplaced->first, fs::copy_options::overwrite_existing, rollbackError);
            if (rollbackError) {
                fs::remove(itReplaced->first, rollbackError);
                fs::copy_file(itReplaced->second, itReplaced->first, fs::copy_options::overwrite_existing, rollbackError);
            }
            if (rollbackError && rollbackFailure.empty()) {
                rollbackFailure = "could not restore " + PathToUtf8(itReplaced->first) + ": " + rollbackError.message();
            }
        }
        for (auto itCreated = created.rbegin(); itCreated != created.rend(); ++itCreated) {
            std::error_code rollbackError;
            fs::remove(*itCreated, rollbackError);
            if (rollbackError && fs::exists(*itCreated, rollbackError) && rollbackFailure.empty()) {
                rollbackFailure = "could not remove " + PathToUtf8(*itCreated) + ": " + rollbackError.message();
            }
        }
    }
    for (const fs::path& temporary : temporaryFiles) {
        std::error_code ignored;
        if (fs::exists(temporary, ignored)) {
            fs::remove(temporary, ignored);
        }
    }
    if (rollbackFailure.empty()) {
        std::error_code ignored;
        fs::remove_all(backup, ignored);
    }
    if (!ok) {
        *error = failure;
        if (!rollbackFailure.empty()) {
            *error += "; rollback failed: " + rollbackFailure + "; the game folder may be partly updated; backup kept at " +
                      PathToUtf8(backup);
        }
        return false;
    }
    return true;
}

bool SpawnHelper(const std::string& stagingRoot, const std::string& installDir, bool restart, std::string* error) {
    const std::string exe = CurrentExePath();
    if (exe.empty()) {
        *error = "cannot find the running game executable";
        return false;
    }
    std::error_code ec;
    const fs::path temp = fs::temp_directory_path(ec);
    if (ec) {
        *error = "cannot find the temporary folder: " + ec.message();
        return false;
    }
    fs::path helperDir;
    for (int attempt = 0; attempt < 20; ++attempt) {
        helperDir = temp / ("starship-coop-helper-" + UniqueSuffix());
        ec.clear();
        if (fs::create_directory(helperDir, ec) && !ec) {
            break;
        }
        helperDir.clear();
    }
    if (helperDir.empty()) {
        *error = "cannot create the update helper folder";
        return false;
    }
    const fs::path helperPath = helperDir / PathFromUtf8(exe).filename();
    fs::copy_file(PathFromUtf8(exe), helperPath, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove_all(helperDir, ignored);
        *error = "cannot copy the update helper: " + ec.message();
        return false;
    }
#if !defined(_WIN32)
    fs::permissions(helperPath, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                     fs::perms::others_read | fs::perms::others_exec,
                    fs::perm_options::add, ec);
#endif
    const std::string pidText = std::to_string(CurrentPid());
    const std::string restartText = restart ? "1" : "0";
#if defined(_WIN32)
    const auto quote = [](const std::wstring& text) {
        if (!text.empty() && text.find_first_of(L" \t\"") == std::wstring::npos) {
            return text;
        }
        std::wstring out = L"\"";
        size_t backslashes = 0;
        for (wchar_t c : text) {
            if (c == L'\\') {
                ++backslashes;
            } else if (c == L'"') {
                out.append(backslashes * 2 + 1, L'\\');
                out.push_back(L'"');
                backslashes = 0;
            } else {
                out.append(backslashes, L'\\');
                backslashes = 0;
                out.push_back(c);
            }
        }
        out.append(backslashes * 2, L'\\');
        out.push_back(L'"');
        return out;
    };
    std::wstring command = quote(helperPath.wstring());
    command += L" --apply-update " + quote(Utf8ToWide(stagingRoot)) + L" " + quote(Utf8ToWide(installDir)) + L" " +
               Utf8ToWide(pidText) + L" " + Utf8ToWide(restartText);
    const fs::path installPath = PathFromUtf8(installDir);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(helperPath.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                       installPath.c_str(), &startup, &process) == 0) {
        const DWORD code = GetLastError();
        std::error_code ignored;
        fs::remove_all(helperDir, ignored);
        *error = "cannot start the update helper (system error " + std::to_string(code) + ")";
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#else
    const std::string helperText = PathToUtf8(helperPath);
    std::vector<std::string> args = { helperText, "--apply-update", stagingRoot, installDir, pidText, restartText };
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    argv.push_back(nullptr);
    const pid_t child = fork();
    if (child < 0) {
        std::error_code ignored;
        fs::remove_all(helperDir, ignored);
        *error = "cannot start the update helper: " + std::string(std::strerror(errno));
        return false;
    }
    if (child == 0) {
        setsid();
        const int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                close(devnull);
            }
        }
        execv(helperText.c_str(), argv.data());
        _exit(127);
    }
    return true;
#endif
}

bool RunHelperIfRequested(int argc, char** argv, int* exitCode) {
    std::vector<std::string> arguments;
#if defined(_WIN32)
    int wideCount = 0;
    LPWSTR* wideArgs = CommandLineToArgvW(GetCommandLineW(), &wideCount);
    if (wideArgs != nullptr) {
        // Use the wide command line for a real helper so non-ASCII paths survive. A test that calls in-process passes
        // made-up argv while the process command line is something else.
        if (wideCount >= 2 && std::wstring(wideArgs[1]) == L"--apply-update") {
            for (int i = 0; i < wideCount; ++i) {
                arguments.push_back(WideToUtf8(wideArgs[i]));
            }
        }
        LocalFree(wideArgs);
    }
    if (arguments.empty()) {
        for (int i = 0; i < argc; ++i) {
            arguments.emplace_back(argv[i] != nullptr ? argv[i] : "");
        }
    }
#else
    for (int i = 0; i < argc; ++i) {
        arguments.emplace_back(argv[i] != nullptr ? argv[i] : "");
    }
#endif
    if (arguments.size() < 2 || arguments[1] != "--apply-update") {
        return false;
    }
    *exitCode = 1;
    if (arguments.size() < 6) {
        return true;
    }
    const std::string stagingRoot = arguments[2];
    const std::string installDir = arguments[3];
    char* end = nullptr;
    const long parentPid = std::strtol(arguments[4].c_str(), &end, 10);
    const bool restart = arguments[5] != "0";
    if (!WaitForProcessExit(parentPid, 120)) {
        WriteResult(installDir, "error the game did not close");
        return true;
    }

    std::string error;
    const bool applied = ApplyStaged(stagingRoot, installDir, &error);
    std::string result;
    if (applied) {
        std::string buildId;
        std::string tag;
        std::string platform;
        std::string versionError;
        if (!ReadLocalVersion(installDir, "", "", &buildId, &tag, &platform, &versionError) || tag.empty()) {
            result = "ok update";
        } else {
            result = "ok " + tag;
        }
    } else {
        result = "error " + error;
    }
    WriteResult(installDir, result);
    RemoveStagingBase(stagingRoot);

    bool launched = true;
    if (restart) {
        std::string launchError;
        launched = LaunchGame(installDir, &launchError);
        if (!launched) {
            WriteResult(installDir, applied ? "error the update was installed, but the game did not start: " + launchError
                                            : result);
        }
    }
    CleanupOwnHelperDir();
    *exitCode = (applied && launched) ? 0 : 1;
    return true;
}

std::string TakeLastResult(const std::string& installDir) {
    std::error_code ec;
    const fs::path path = PathFromUtf8(installDir) / kResultFileName;
    if (!fs::is_regular_file(path, ec)) {
        return {};
    }
    std::string text;
    std::string error;
    if (!ReadTextFile(path, &text, &error)) {
        return {};
    }
    fs::remove(path, ec);
    return Trim(text);
}

void CleanupOldTemp() {
    std::error_code ec;
    const fs::path temp = fs::temp_directory_path(ec);
    if (ec) {
        return;
    }
    const auto now = fs::file_time_type::clock::now();
    fs::directory_iterator it(temp, ec);
    const fs::directory_iterator end;
    if (ec) {
        return;
    }
    for (; it != end; it.increment(ec)) {
        if (ec) {
            break;
        }
        const std::string name = it->path().filename().string();
        std::string prefix;
        if (name.rfind("starship-coop-helper-", 0) == 0) {
            prefix = "starship-coop-helper-";
        } else if (name.rfind("starship-coop-update-", 0) == 0) {
            prefix = "starship-coop-update-";
        } else if (name.rfind("starship-coop-backup-", 0) == 0) {
            prefix = "starship-coop-backup-";
        } else {
            continue;
        }
        const std::string rest = name.substr(prefix.size());
        const size_t dash = rest.find('-');
        long pid = 0;
        if (dash != std::string::npos) {
            pid = std::strtol(rest.substr(0, dash).c_str(), nullptr, 10);
        }
        if (pid == CurrentPid() || ProcessAlive(pid)) {
            continue;
        }
        std::error_code timeError;
        const fs::file_time_type modified = it->last_write_time(timeError);
        if (!timeError && now - modified < std::chrono::seconds(60)) {
            continue;
        }
        std::error_code removeError;
        fs::remove_all(it->path(), removeError);
    }
}

// ----- background center -----

struct Center::Impl {
    mutable std::mutex mutex;
    std::thread thread;
    std::atomic<bool> cancel{ false };
    Status status;
    bool openNotes = false;
    bool sessionActive = false;
    std::string installDir;
    std::string fallbackBuildId;
    std::string fallbackTag;

    void JoinWorker() {
        if (thread.joinable()) {
            if (thread.get_id() == std::this_thread::get_id()) {
                thread.detach();
            } else {
                thread.join();
            }
        }
    }
};

Center::Center() : mImpl(std::make_unique<Impl>()) {
}

Center::~Center() {
    Shutdown();
}

void Center::Init(const std::string& installDir, const std::string& fallbackBuildId, const std::string& fallbackTag) {
    mImpl->cancel.store(false);
    mImpl->JoinWorker();
    CleanupOldTemp();

    const std::string result = TakeLastResult(installDir);
    std::string buildId;
    std::string tag;
    std::string platform;
    std::string versionError;
    const bool versionOk = ReadLocalVersion(installDir, fallbackBuildId, fallbackTag, &buildId, &tag, &platform,
                                            &versionError);
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    mImpl->installDir = installDir;
    mImpl->fallbackBuildId = fallbackBuildId;
    mImpl->fallbackTag = fallbackTag;
    mImpl->openNotes = false;
    mImpl->sessionActive = false;
    mImpl->status = Status();
    mImpl->status.currentBuildId = buildId;
    mImpl->status.currentTag = tag;
    mImpl->status.currentLabel = FormatCurrentLabel(buildId, tag);
    mImpl->status.state = State::Idle;
    if (!Supported()) {
        mImpl->status.state = State::Unsupported;
        mImpl->status.message = "The in-game updater works on Windows and Linux x64 only.";
        return;
    }
    if (!versionOk) {
        mImpl->status.state = State::Error;
        mImpl->status.error = versionError;
        mImpl->status.message = "Could not read the game version.";
        return;
    }
    if (StartsWith(result, "ok ")) {
        const std::string updated = Trim(result.substr(3));
        mImpl->status.message = updated.empty() || updated == "update" ? "Update installed." : "Updated to " + updated + ".";
    } else if (StartsWith(result, "error ")) {
        mImpl->status.state = State::Error;
        mImpl->status.error = Trim(result.substr(6));
        mImpl->status.message = "The last update did not finish.";
    }
}

void Center::Shutdown() {
    mImpl->cancel.store(true);
    mImpl->JoinWorker();
}

void Center::CheckAsync() {
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        if (mImpl->sessionActive) {
            mImpl->status.message = "Leave the Co-op session before you update.";
            return;
        }
        if (mImpl->status.state == State::Checking || mImpl->status.state == State::Downloading ||
            mImpl->status.state == State::Verifying || mImpl->status.state == State::Extracting ||
            mImpl->status.state == State::ReadyToInstall) {
            return;
        }
        if (!Supported()) {
            mImpl->status.state = State::Unsupported;
            mImpl->status.message = "The in-game updater works on Windows and Linux x64 only.";
            return;
        }
    }
    // The previous worker has finished when the state is no longer busy. Join it outside the lock: the worker takes
    // the same lock just before it ends.
    mImpl->JoinWorker();
    mImpl->cancel.store(false);
    std::string installDir;
    std::string fallbackBuildId;
    std::string fallbackTag;
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        installDir = mImpl->installDir;
        fallbackBuildId = mImpl->fallbackBuildId;
        fallbackTag = mImpl->fallbackTag;
        mImpl->openNotes = false;
        mImpl->status.state = State::Checking;
        mImpl->status.message = "Checking for updates...";
        mImpl->status.error.clear();
        mImpl->status.progress = 0.0;
        mImpl->status.progressKnown = false;
        mImpl->status.stagingRoot.clear();
        mImpl->status.updateAvailable = false;
        mImpl->status.latestTag.clear();
        mImpl->status.releaseNotes.clear();
        mImpl->status.releasePageUrl.clear();
        mImpl->status.assetName.clear();
        mImpl->status.assetUrl.clear();
        mImpl->status.sumsUrl.clear();
    }
    mImpl->thread = std::thread([this, installDir, fallbackBuildId, fallbackTag]() {
        const std::string platform = PlatformName();
        const std::string api = ApiUrl();
        Status result = CheckForUpdate(installDir, platform, fallbackBuildId, fallbackTag, api, 20,
                                       [this]() { return mImpl->cancel.load(); });
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        if (mImpl->cancel.load() && result.state == State::Idle) {
            mImpl->status.state = State::Idle;
            mImpl->status.message = "Check cancelled.";
            mImpl->status.error.clear();
            mImpl->status.progressKnown = false;
            return;
        }
        mImpl->status = result;
        if (result.state == State::UpdateAvailable) {
            mImpl->openNotes = true;
        }
    });
}

void Center::DownloadAsync() {
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        if (mImpl->sessionActive) {
            mImpl->status.message = "Leave the Co-op session before you update.";
            return;
        }
        if (mImpl->status.state == State::Checking || mImpl->status.state == State::Downloading ||
            mImpl->status.state == State::Verifying || mImpl->status.state == State::Extracting ||
            mImpl->status.state == State::ReadyToInstall) {
            return;
        }
        const bool canRetry = mImpl->status.state == State::UpdateAvailable ||
                              (mImpl->status.state == State::Error && !mImpl->status.assetUrl.empty());
        if (!canRetry || mImpl->status.assetUrl.empty() || mImpl->status.assetName.empty() ||
            mImpl->status.sumsUrl.empty()) {
            return;
        }
    }
    // Join outside the lock: the worker takes the same lock just before it ends.
    mImpl->JoinWorker();
    mImpl->cancel.store(false);
    Status checked;
    std::string platform;
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        checked = mImpl->status;
        platform = PlatformName();
        mImpl->openNotes = false;
        mImpl->status.state = State::Downloading;
        mImpl->status.message = "Downloading package...";
        mImpl->status.error.clear();
        mImpl->status.progress = 0.0;
        mImpl->status.progressKnown = false;
        mImpl->status.stagingRoot.clear();
    }
    mImpl->thread = std::thread([this, checked, platform]() {
        Status result = DownloadAndStage(
            checked, platform, std::string(), 120,
            [this](double value) {
                std::lock_guard<std::mutex> lock(mImpl->mutex);
                mImpl->status.progress = std::clamp(value, 0.0, 1.0);
                mImpl->status.progressKnown = true;
            },
            [this](const char* phase) {
                std::lock_guard<std::mutex> lock(mImpl->mutex);
                const std::string text = phase != nullptr ? phase : "";
                mImpl->status.message = text;
                if (text.find("Checking checksum") != std::string::npos ||
                    text.find("Checking package") != std::string::npos) {
                    mImpl->status.state = State::Verifying;
                } else if (text.find("Unpacking update") != std::string::npos) {
                    mImpl->status.state = State::Extracting;
                } else if (text.find("Downloading") != std::string::npos) {
                    mImpl->status.state = State::Downloading;
                }
            },
            [this]() { return mImpl->cancel.load(); });
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        if (mImpl->cancel.load() && result.state == State::UpdateAvailable && result.message == "Update cancelled.") {
            mImpl->status = result;
            mImpl->openNotes = false;
            return;
        }
        mImpl->status = result;
        mImpl->openNotes = false;
    });
}

void Center::Cancel() {
    mImpl->cancel.store(true);
}

void Center::SetSessionActive(bool active) {
    bool cancelNow = false;
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        if (mImpl->sessionActive == active) {
            return;
        }
        mImpl->sessionActive = active;
        cancelNow = active;
    }
    if (cancelNow) {
        mImpl->cancel.store(true);
    }
}

void Center::DiscardStaged() {
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        if (mImpl->status.state == State::Checking || mImpl->status.state == State::Downloading ||
            mImpl->status.state == State::Verifying || mImpl->status.state == State::Extracting) {
            return;
        }
    }
    // Join outside the lock: the worker takes the same lock just before it ends.
    mImpl->JoinWorker();
    std::string staging;
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        staging = mImpl->status.stagingRoot;
        mImpl->status.stagingRoot.clear();
        if (mImpl->status.state == State::ReadyToInstall) {
            mImpl->status.state = State::UpdateAvailable;
        }
        mImpl->status.message = "Update cancelled.";
        mImpl->status.error.clear();
        mImpl->status.progress = 0.0;
        mImpl->status.progressKnown = false;
    }
    RemoveStagingBase(staging);
}

bool Center::SpawnInstaller(bool restart, std::string* error) {
    std::string staging;
    std::string installDir;
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        if (mImpl->sessionActive) {
            if (error != nullptr) {
                *error = "Leave the Co-op session before you install an update.";
            }
            return false;
        }
        if (mImpl->status.state != State::ReadyToInstall || mImpl->status.stagingRoot.empty()) {
            if (error != nullptr) {
                *error = "the update is not ready to install";
            }
            return false;
        }
        staging = mImpl->status.stagingRoot;
        installDir = mImpl->installDir;
    }
    if (!SpawnHelper(staging, installDir, restart, error)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    mImpl->status.state = State::Idle;
    mImpl->status.message = "Installing update...";
    mImpl->status.progressKnown = false;
    return true;
}

Status Center::GetStatus() const {
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    return mImpl->status;
}

bool Center::ConsumeOpenNotes() {
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    const bool value = mImpl->openNotes;
    mImpl->openNotes = false;
    return value;
}

void Center::ClearOpenNotes() {
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    mImpl->openNotes = false;
}

} // namespace CoopUpdate

#else

namespace CoopUpdate {

struct Center::Impl {};

Center::Center() : mImpl(std::make_unique<Impl>()) {
}

Center::~Center() = default;

TagVersion ParseTag(const std::string&) {
    return {};
}

bool IsPrerelease(const std::string&) {
    return false;
}

int CompareTags(const TagVersion&, const TagVersion&) {
    return 0;
}

bool Supported() {
    return false;
}

const char* PlatformName() {
    return "";
}

std::string InstallDir() {
    return {};
}

std::string CurrentExePath() {
    return {};
}

std::string ApiUrl() {
    return {};
}

std::string DefaultReleasesUrl() {
    return "";
}

bool ReadLocalVersion(const std::string&, const std::string&, const std::string&, std::string*, std::string*,
                      std::string*, std::string* error) {
    if (error != nullptr) {
        *error = "the in-game updater is not supported on this system";
    }
    return false;
}

std::string FormatCurrentLabel(const std::string& buildId, const std::string& releaseTag) {
    if (!releaseTag.empty()) {
        return releaseTag;
    }
    return buildId.empty() ? "unknown build" : "test build " + buildId;
}

bool Sha256File(const std::string&, std::string*, std::string* error) {
    if (error != nullptr) {
        *error = "the in-game updater is not supported on this system";
    }
    return false;
}

std::string Sha256Hex(const std::string&) {
    return {};
}

Status CheckForUpdate(const std::string&, const std::string&, const std::string&, const std::string&,
                      const std::string&, int, const std::function<bool()>&) {
    Status status;
    status.state = State::Unsupported;
    status.message = "The in-game updater works on Windows and Linux x64 only.";
    return status;
}

Status DownloadAndStage(const Status& checked, const std::string&, const std::string&, int,
                        const std::function<void(double)>&, const std::function<void(const char*)>&,
                        const std::function<bool()>&) {
    Status status = checked;
    status.state = State::Unsupported;
    status.message = "The in-game updater works on Windows and Linux x64 only.";
    return status;
}

bool ApplyStaged(const std::string&, const std::string&, std::string* error) {
    if (error != nullptr) {
        *error = "the in-game updater is not supported on this system";
    }
    return false;
}

bool SpawnHelper(const std::string&, const std::string&, bool, std::string* error) {
    if (error != nullptr) {
        *error = "the in-game updater is not supported on this system";
    }
    return false;
}

bool RunHelperIfRequested(int, char**, int*) {
    return false;
}

std::string TakeLastResult(const std::string&) {
    return {};
}

void CleanupOldTemp() {
}

void Center::Init(const std::string&, const std::string&, const std::string&) {
}

void Center::Shutdown() {
}

void Center::CheckAsync() {
}

void Center::DownloadAsync() {
}

void Center::Cancel() {
}

void Center::SetSessionActive(bool) {
}

void Center::DiscardStaged() {
}

bool Center::SpawnInstaller(bool, std::string* error) {
    if (error != nullptr) {
        *error = "the in-game updater is not supported on this system";
    }
    return false;
}

Status Center::GetStatus() const {
    Status status;
    status.state = State::Unsupported;
    status.message = "The in-game updater works on Windows and Linux x64 only.";
    return status;
}

bool Center::ConsumeOpenNotes() {
    return false;
}

void Center::ClearOpenNotes() {
}

} // namespace CoopUpdate

#endif
