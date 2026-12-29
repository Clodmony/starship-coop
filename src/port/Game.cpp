#include <libultraship.h>

#include <cstring>
#include <Fast3D/interpreter.h>
#include "Engine.h"
#include "port/coop/sync/lockstep_game.h" // COOP: a frame waits for every player's input (#20)
#include "port/coop/test/stop_signal.h" // COOP: clean exit on SIGTERM in test runs (#71)
#include "port/coop/ui/menu_window.h" // COOP: Steam's +connect_lobby argument (WP-26)
#include "port/coop/update/update.h" // COOP: in-game update center helper mode (#358 follow-up)

extern "C" {
#include <sf64mesg.h>
    void Main_SetVIMode(void);
    void Main_Initialize(void);
    void Main_ThreadEntry(void* arg);
    void Lib_FillScreen(u8 setFill);
    void Graphics_ThreadUpdate();
    void AudioThread_CreateTask();
}

extern "C"
void Graphics_PushFrame(Gfx* data) {
    GameEngine::ProcessGfxCommands(data);
}

extern "C" void Timer_Update();

void push_frame() {
    if (CoopSyncGame_HoldFrame()) { // COOP: no game frame and no audio frame without every player's input (#20)
        return;
    }
    Graphics_ThreadUpdate();
    GameEngine::StartAudioFrame();
    GameEngine::Instance->StartFrame();
    Timer_Update();
    // thread5_iteration();
    GameEngine::EndAudioFrame();
}

#ifdef _WIN32
int SDL_main(int argc, char **argv) {
#else
#if defined(__cplusplus) && defined(PLATFORM_IOS)
extern "C"
#endif
int main(int argc, char *argv[]) {
#endif
    int updateExit = 0;
    if (CoopUpdate::RunHelperIfRequested(argc, argv, &updateExit)) {
        return updateExit;
    }
    // COOP: Steam starts the game with "+connect_lobby <lobby>" when a friend clicks "Join game" while the game is not
    // running (WP-26): the Co-op window joins that lobby once Steam is OK.
    for (int i = 1; (i + 1) < argc; i++) {
        if (std::strcmp(argv[i], "+connect_lobby") == 0) {
            CoopUi::SetConnectLobby(argv[i + 1]);
            break;
        }
    }
    GameEngine::Create();
    Main_SetVIMode();
    Lib_FillScreen(1);
    Main_Initialize();
    Main_ThreadEntry(NULL);
    // COOP: in a test run a stop signal ends the loop as closing the window does, see stop_signal.h (#71)
    while (WindowIsRunning() && !CoopStopSignal_Requested()) {
        push_frame();
    }
    GameEngine::Instance->Destroy();
    return 0;
}