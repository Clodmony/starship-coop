// The game's own folder, see app_folder.h.

#include "app_folder.h"

#include <cstdlib>
#include <cstring>
#include <string>

#include "libultraship/src/Context.h"

extern "C" void CoopAppFolder_Path(char* out, size_t cap) {
    // SHIP_HOME names the folder the tools give a game (tools/coop/replay.py): honour it here on every platform, as
    // libultraship does on Linux only. A relative "." (a portable Windows build) hides the folder from the log, which
    // names its own file in its first line.
    const char* shipHome = std::getenv("SHIP_HOME");
    std::string path = ((shipHome != NULL) && (shipHome[0] != '\0')) ? std::string(shipHome)
                                                                     : Ship::Context::GetAppDirectoryPath();

    while (!path.empty() && ((path.back() == '/') || (path.back() == '\\'))) {
        path.pop_back();
    }
    if (cap == 0) {
        return;
    }
    std::strncpy(out, path.c_str(), cap - 1);
    out[cap - 1] = '\0';
}
