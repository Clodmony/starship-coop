#pragma once

// In-game update center for Starship Co-op (#358 follow-up). It checks the project's GitHub releases, shows the release
// notes, downloads and checks the package for this system, and stages it for install. The game then starts a helper
// copy of itself with --apply-update: the helper waits for the game to close, replaces the game files with rollback,
// and starts the game again. Windows and Linux x64 only; other builds get a stub.

#include <functional>
#include <memory>
#include <string>

namespace CoopUpdate {

struct TagVersion {
    int major = 0;
    int minor = 0;
    int patch = 0;
    int stage = 0; // 0 alpha, 1 beta, 2 rc, 3 final
    int number = 0;
    bool valid = false;
};

TagVersion ParseTag(const std::string& tag);
bool IsPrerelease(const std::string& tag);
int CompareTags(const TagVersion& a, const TagVersion& b);

enum class State {
    Idle,
    Checking,
    UpdateAvailable,
    UpToDate,
    Downloading,
    Verifying,
    Extracting,
    ReadyToInstall,
    Error,
    Unsupported,
};

struct Status {
    State state = State::Idle;
    std::string message;
    std::string error;
    std::string currentTag;
    std::string currentBuildId;
    std::string currentLabel;
    std::string latestTag;
    std::string releaseNotes;
    std::string releasePageUrl;
    std::string assetName;
    std::string assetUrl;
    std::string sumsUrl;
    std::string stagingRoot;
    double progress = 0.0;
    bool progressKnown = false;
    bool updateAvailable = false;
    bool busy = false;
};

// True on Windows and Linux x64 builds where the in-game updater is compiled in.
bool Supported();
// "windows-x64" or "linux-x64"; empty on other systems.
const char* PlatformName();
// Folder of the running game. SF64_COOP_UPDATE_INSTALL_DIR overrides it for tests.
std::string InstallDir();
std::string CurrentExePath();
// Releases API URL. SF64_COOP_UPDATE_API overrides it for tests and mirrors.
std::string ApiUrl();
std::string DefaultReleasesUrl();

// Reads version.txt in installDir. When the file is missing, uses the compiled build id and tag (a test build).
bool ReadLocalVersion(const std::string& installDir, const std::string& fallbackBuildId, const std::string& fallbackTag,
                      std::string* buildId, std::string* releaseTag, std::string* platform, std::string* error);
std::string FormatCurrentLabel(const std::string& buildId, const std::string& releaseTag);

bool Sha256File(const std::string& path, std::string* hex, std::string* error);
std::string Sha256Hex(const std::string& data);

// Synchronous check. Returns UpdateAvailable, UpToDate or Error.
Status CheckForUpdate(const std::string& installDir, const std::string& platform, const std::string& fallbackBuildId,
                      const std::string& fallbackTag, const std::string& apiUrl, int timeoutSeconds = 20,
                      const std::function<bool()>& cancelled = {});

// Synchronous download, checksum check, safe unpack and package check. On success returns ReadyToInstall with
// stagingRoot set; the caller must keep that folder for ApplyStaged or SpawnHelper.
Status DownloadAndStage(const Status& checked, const std::string& platform, const std::string& tempParent,
                        int timeoutSeconds = 120, const std::function<void(double)>& progress = {},
                        const std::function<void(const char*)>& phase = {},
                        const std::function<bool()>& cancelled = {});

// Copies a staged package over installDir, keeps other files, and puts replaced files back if a write fails.
bool ApplyStaged(const std::string& stagingRoot, const std::string& installDir, std::string* error);

// Copies this executable to a temp helper and starts it with --apply-update. The helper waits for this process to
// exit, applies the staged update and (when restart is true) starts the game again.
bool SpawnHelper(const std::string& stagingRoot, const std::string& installDir, bool restart, std::string* error);

// Called at the top of main. Returns true when this process is the update helper, with the exit code in exitCode.
bool RunHelperIfRequested(int argc, char** argv, int* exitCode);

// Reads and removes update-result.txt written by the helper: "ok <tag>" or "error <text>". Empty when none.
std::string TakeLastResult(const std::string& installDir);

// Removes old temp update folders (best effort).
void CleanupOldTemp();

// Background controller for the Co-op window.
class Center {
  public:
    Center();
    ~Center();
    Center(const Center&) = delete;
    Center& operator=(const Center&) = delete;

    void Init(const std::string& installDir, const std::string& fallbackBuildId, const std::string& fallbackTag);
    void Shutdown();
    void CheckAsync();
    void DownloadAsync();
    void Cancel();
    // True while a Co-op session is open: blocks checks, downloads and installs, and cancels a running check or download.
    void SetSessionActive(bool active);
    void DiscardStaged();
    bool SpawnInstaller(bool restart, std::string* error);
    Status GetStatus() const;
    bool ConsumeOpenNotes();
    void ClearOpenNotes();

  private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
};

} // namespace CoopUpdate
