#pragma once

// Steam relay glue for the Co-op window (WP-26): the real Steam backend behind the menu's Steam controls (menu.h,
// CoopMenuBackend.steamInfo, steamHost, steamConnect, steamInvite and steamJoinRequest). menu.c knows nothing of
// Steam; menu_window.cpp passes these functions in its backend, or NULLs when the build has no Steam support
// (USE_STEAM_RELAY off).
//
// The Steam library is the player's own 64-bit one next to Starship.exe (steam_api64.dll on Windows, libsteam_api.so
// on Linux) or on the system's search path; no Steamworks SDK is linked or needed to build. The library is loaded at
// run time (transport_steam.h).
//
// The gCoopSteamAppId setting (0, the default, is automatic) picks the Steam app ID. Automatic: when Steam starts the
// game (SteamAppId) it runs as Steam's own app ID with no steam_appid.txt written; started any other way it runs as 480
// (Spacewar, Valve's sample app that every Steam user has). Any other setting runs as that app ID on every launch.

#include "menu.h"

#ifdef __cplusplus
extern "C" {
#endif

// What a game started outside Steam runs as without its own app ID setting.
#define COOP_MENU_STEAM_APP_ID_DEFAULT 480

// The game's Steam app ID setting (gCoopSteamAppId): 0, the default, lets Steam decide as above; any other number is
// the app ID to run as, written to steam_appid.txt even when Steam starts the game. Call before the first Steam call.
void CoopMenuSteam_SetAppId(uint32_t appId);

// CoopMenuBackend.steamFindHost: finds a public Steam lobby by its host's Steam name (CoopMenu_JoinSteam with a name).
// Uses the Steam connection kept open while idle (opens it if needed) and asks the flat backend each tick: 0 the
// lobby search or the lobby join is on its way, 1 hostId (and hostName when the lobby has one) holds the host, 2 it
// failed and why says why, as a line for the player.
// CoopMenuBackend.steamInfo: opens Steam (or replaces the Steam connection the window keeps open while idle) to read
// this player's Steam ID and Steam name, and stays open while Steam is OK so Steam callbacks (a friend's join
// request) can arrive. out->id and out->name hold the ID and the name when Steam is ready (name "" when Steam has
// none); otherwise out->state says why not (never UNCHECKED).
void CoopMenuSteam_Info(CoopMenuSteamInfo* out);
// CoopMenuBackend.steamHost / steamConnect: open Steam and a transport that owns the backend until the session closes.
// NULL on failure, with out filled in as steamInfo does; on a connect that fails for another reason while Steam itself
// opened, out->id still holds this player's Steam ID, so the menu can name an own-ID refusal. A Steam host also asks
// Steam for a lobby with its Steam name: public, so friends see "Join game" in their Steam friends list and other
// players can join by the host's Steam name or find it in the Public games list; friendsOnly makes a friends-only
// lobby, which is in no list and found by no name (friends join from their friends list or an invite). A library
// without lobby support still hosts, and the Steam ID can be typed as before.
CoopTransport* CoopMenuSteam_Host(CoopMenuSteamInfo* out, bool friendsOnly, const CoopNetConfig* config);
// steamConnect also fills out->hostName with the host's Steam name when Steam has one for that ID.
CoopTransport* CoopMenuSteam_Connect(const char* hostId, CoopMenuSteamInfo* out, const CoopNetConfig* config);
// CoopMenuBackend.steamInvite: opens Steam's invite window for the lobby of the game this player hosts over Steam.
bool CoopMenuSteam_Invite(char* why, size_t whySize);
// CoopMenuBackend.steamFindHost: finds a public Steam lobby that hosts under a Steam name; 0 the search or the lobby
// join is on its way, 1 hostId (and hostName when the lobby has one) holds the host's Steam ID and name, 2 it failed
// and why is the line for the player (the Steam line when Steam cannot be used, else what the backend saw).
int CoopMenuSteam_FindHost(const char* name, char* hostId, size_t hostIdSize, char* hostName, size_t hostNameSize,
                           char* why, size_t whySize);
// CoopMenuBackend.steamJoinRequest: pumps Steam callbacks while no session is open; 0 no request, 1 hostId holds the
// host's Steam ID of a friend who asked to play (the friends list's "Join game" or an accepted invite), 2 it failed
// and why says why. The menu asks Steam at its first idle tick (steamInfo) and pumps this on every idle tick after
// that, so no Co-op window has to be opened first; a request brings the window up (CoopMenu_WantsEyes).
int CoopMenuSteam_JoinRequest(char* hostId, size_t hostIdSize, char* why, size_t whySize);
// CoopMenuBackend.steamJoinLobby: joins the Steam lobby lobbyId (Steam's +connect_lobby argument) and reads its
// owner; 0 the lobby join is on its way, 1 hostId holds the host's Steam ID, 2 it failed and why says why.
int CoopMenuSteam_JoinLobby(const char* lobbyId, char* hostId, size_t hostIdSize, char* why, size_t whySize);
// CoopMenuBackend.steamPresence: tells Steam what friends see while a Steam session is open: the rich presence
// ("status": hosting or playing on Steam, the player count and the game version) and, on the host, the lobby data
// ("players" as "2/4", and "version"); players 0 clears the rich presence. Only talks to Steam when something
// changed.
void CoopMenuSteam_Presence(bool hosting, int players);
// The session over Steam ended: the transport and its backend are closed already, and its lobby with them.
void CoopMenuSteam_Forget(void);
// CoopMenuBackend.steamFriends: fills up to max friends with online state and rich presence hosting details (follow-up
// item 2). Returns the count, 0 when Steam is not open or has no friends interface.
int CoopMenuSteam_Friends(CoopMenuSteamFriend* out, int max);
// CoopMenuBackend.steamInviteFriend: invites a friend to the current lobby (Steam session or Open Net lobby).
bool CoopMenuSteam_InviteFriend(uint64_t friendId, char* why, size_t whySize);
// CoopMenuBackend.steamHandoff: hands over an Open Net room carried in the Steam lobby that was just joined.
bool CoopMenuSteam_Handoff(char* server, size_t serverSize, uint16_t* port, char* room, size_t roomSize);
// CoopMenuBackend.steamOpenNetPresence: while a public Open Net room is hosted, publishes its server and room in
// Steam rich presence and a public Steam lobby, so Steam friends see the room and an invite joins Open Net. The lobby
// is marked starship=opennet and carries hostname (this player's Steam name), players ("2/4", players = players in
// the room now, host included) and version, so the Steam tab's Public games list shows the room. Call with room "" or
// NULL when no public Open Net room is hosted: clears the rich presence and closes the lobby.
void CoopMenuSteam_OpenNetPresence(const char* server, uint16_t port, const char* room, int players);
// CoopMenuBackend.steamLobbies: lists the public games for the Steam tab's Public games list, the open Steam Co-op
// lobbies and the Open Net public rooms published on Steam (two filtered Steam lobby searches, starship=coop then
// starship=opennet). Uses the idle Steam connection (opens it if needed) and asks the flat backend each tick: 0 the
// lobby list is on its way, 1 done (count games in out, at most max), 2 it failed and why says why, as a line for the
// player. The list stays watched afterwards.
int CoopMenuSteam_Lobbies(CoopMenuPublicGame* out, int max, int* count, char* why, size_t whySize);
// CoopMenuBackend.steamLobbiesWatch: live updates of the list the last CoopMenuSteam_Lobbies call handed out: 1 when
// out and count hold the list after a change (a lobby filled up, closed or left, a player count or version changed, a
// host name was checked against Steam), 0 when nothing changed, 2 on an error (why says why).
int CoopMenuSteam_LobbiesWatch(CoopMenuPublicGame* out, int max, int* count, char* why, size_t whySize);

#ifdef __cplusplus
}
#endif
