# Wire protocol

Status: the transport (WP-20), the session handshake (WP-21), the characters (WP-34), the level start (WP-24), the
session's save (decision 0009 item 8), the players' names (#258), lockstep (WP-22), the desync check (WP-23), the co-op
log (#172), the handover (#189), the recovery (a session that survives a lost player or a desync) and the dump of a
desync frame (#189), the repair of a desync in place (decision 0016), the players' pictures, the ship colors and ship models, the proximity voice chat and
the text chat, the game modes, the follow-up late join, room controls and target callout, the split-screen pair as one client, and per-seat identity and room readiness exist, as do the co-op customization choices (shared or separate lives with a life count, friendly-fire strength, two-color vehicles with custom RGB and shareable palette codes, saved player profiles and readable room preset codes); `COOP_PROTOCOL_VERSION` is 26 (version 26 adds a ship model byte per seat to `SESSION_SHIP`, 0x001C, for the game's own ships the lobby picker offers: 10 bytes for a client's choice and 36 for the host's list, ship models 0 to 8; version 25 adds `SESSION_ROOM` 0x001F, the host's room info for the in-game lobby; the level start carries the host's balance choice, follow-up item 10; version 17 adds `SESSION_REMOVE` and `CALLOUT`, and the closed-room and full-room refusal bits; version 18 gives peers explicit seat pairs: `SESSION_HELLO` has a pair flag, `SESSION_WELCOME` names two seats, `SESSION_PICK` names a slot, and `SESSION_REJOIN` carries a second character; version 19 adds `SESSION_READY` 0x001E for a client's ready state and the host's room state, and each owned seat carries its own name and picture; version 20 adds the join code and per-seat ship colors; version 21 adds `VOICE_PRIVATE` 0x0084 for private player-to-player radio, leaving `VOICE` unchanged; version 22 switches both voice messages to IMA ADPCM compression (167 and 168 bytes) and updates the private radio controls; version 23 adds a second accent choice per seat to `SESSION_SHIP` and puts shared lives and friendly fire in the level start values; version 24 adds custom RGB to `SESSION_SHIP` (9 bytes for a client's choice and 32 for the host's list, schemes 0 to 8 and accents 0 to 9) and a life count to the level start values: value 174, with friendly fire at 175, the checkpoint flag at 176, the checkpoint at 177 to 186 and 187 values in all).
Other sync and game messages come
with their work packages. This page sets the rules so parallel work does not collide.

## Rules

1. **Every message has an id from the registry below**, reserved in the same PR that adds the message. Ranges per
   area keep parallel branches from picking the same number; take the next free id in your area's range.
2. **Versioned handshake.** The first exchange carries a protocol version, the build id (git commit), the ROM version
   (the game version of each loaded archive), the values of the simulation-affecting CVars and the platform (OS,
   CPU, compiler with its version). A different protocol version, build, ROM or CVar refuses the connection with a
   message the player can read. A different platform only warns, on both sides, with both platforms named
   ([decision 0010](decisions/0010-cross-platform-sessions.md)): lockstep needs every client to compute the same game,
   nobody has compared two platforms, and the desync check (WP-23) is what shows whether two do. A refusal names the
   platform too when it differs as well. Bump `COOP_PROTOCOL_VERSION` whenever a message layout changes.
3. **Explicit layout.** Little-endian, fixed-size integer types, no raw `memcpy` of game structs (they hold pointers
   and padding). Write a serializer per message.
4. **Frame-stamped.** Messages that belong to a game frame carry that frame number.
5. **No game data on the wire** beyond what the protocol needs (no asset or ROM bytes).
6. Document each message here: id, name, direction, fields, when it is sent.

## Transport over UDP

Decided in [0004](decisions/0004-transport.md); the code is in `src/port/coop/net/`. A datagram holds one message and
at most 1200 bytes, so a payload holds at most 1176. Larger messages are refused, there is no fragmentation.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | CRC-32 of everything after this field |
| 4 | 2 | Magic `0x4353` |
| 6 | 1 | `COOP_PROTOCOL_VERSION` |
| 7 | 1 | Flags. Bit 0: reliable lane |
| 8 | 2 | Message id |
| 10 | 2 | Payload size |
| 12 | 4 | Connection id, the nonce in the client's connect request |
| 16 | 2 | Sequence number of this message on its lane |
| 18 | 2 | Ack: the first reliable sequence number still missing here |
| 20 | 4 | Ack bits: bit n set means sequence number ack + 1 + n has arrived |
| 24 | size | Payload |

The first 16 bytes keep their meaning in every version, and so does the refuse message, so that two versions can tell
each other apart. A datagram with a bad checksum, a bad magic or a size that does not match is dropped unread.

- **Reliable lane:** ordered, delivered exactly once. Up to 128 messages in flight per direction; after that `send`
  returns false. A message is resent until acknowledged, first after the measured round trip plus margin (50 to
  1000 ms), then at twice that delay each time, at most every 1000 ms.
- **Unreliable lane:** may be lost or arrive out of order, never delivered twice. Sequence numbers count separately,
  and only serve to drop duplicates. Something 64 or more behind the newest number counts as a duplicate.
- **Connecting:** the client repeats `CONNECT_REQUEST` every 200 ms until the host accepts or refuses, or the timeout
  passes. The host keeps peers apart by address and connection id. A client ignores the sender's address and goes by
  the connection id, because a host with several addresses may answer from another one.
- **Staying connected:** both sides ping every 250 ms, which also measures the round trip. A connection that hears
  nothing valid for 5000 ms ends with a timeout. A goodbye is sent three times and not acknowledged.
- **A connection the host no longer holds:** a host answers a datagram of a connection it does not hold (any message
  but a connect request or a goodbye) with one `DISCONNECT` for that connection id, and counts it in
  `strayDatagrams`. So a client the host dropped while the client could not hear, for example one that sent no input
  for too long, ends as closed with its next datagram and not by its own time-out, and can come back (Recovery). A
  stray goodbye gets no answer.
- **Not provided:** encryption, peer authentication, IPv6.

## Relay server

A relay server (`tools/coop/relay_server.py`, with the game side in `src/port/coop/net/relay.c`) lets players join with a
room code through one UDP port, so no player needs router port forwarding. It forwards whole game datagrams unchanged,
in both directions; the game messages and `COOP_PROTOCOL_VERSION` stay the same. A game and the relay also exchange
small control datagrams. Their magic does not overlap a game datagram (a game datagram has its CRC and its own magic at
byte 4), so the transport takes control datagrams out before `CoopNetCore_Receive`.

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | Magic `SRCOOPR1` (ASCII) |
| 8 | 1 | Type, see the table below |
| 9 | 8 | Room code: 8 upper-case letters or digits, or `--------` for a CHECK of the relay alone |
| 17 | ... | Payload, see the table below |

| Type | Name | Direction | Payload |
|---|---|---|---|
| 1 | `HOST_REGISTER` | game to relay, every 1 s | none |
| 2 | `CLIENT_JOIN` | game to relay, every 1 s | none |
| 3 | `HOST_STATE` | relay to host | client count (1), then that many relay-side UDP ports, little-endian 2 bytes each |
| 4 | `PUNCH` | host to a relay-side client port | none |
| 5 | `JOIN_RESULT` | relay to joining client | result (1): 0 accepted, 1 no such room, 2 room full, 3 host closed the room |
| 6 | `HOST_RESULT` | relay to host | result (1): 0 registered, 1 room in use, 2 relay full, 3 blocked by an admin |
| 7 | `CHECK` | game to relay | none |
| 8 | `CHECK_REPLY` | relay to checking game | result (1): 0 server up, 1 room open, 2 room not found, 3 room full; room player count (1, host plus joined clients) |
| 9 | `HOST_RELEASE` | host to relay | none; closes the room for every client |

- **Host:** opens a local UDP socket and sends `HOST_REGISTER` to the relay's main port (default 46464) at start and
every 1 s. The relay answers with `HOST_RESULT` and `HOST_STATE` from its main port. When a host closes its relay
transport it sends `HOST_RELEASE`, so the room code is free at once and its clients get `JOIN_RESULT` 3.
- **Client:** opens a local UDP socket and sends `CLIENT_JOIN` to the relay's main port at start and every 1 s. Its core
dials the relay's main port; the client core ignores the source address of answers, as on a direct connection. Every
`CLIENT_JOIN` gets `JOIN_RESULT`: a missing or full room and a room the host closed end the join at once with a clear
message, instead of waiting for the session time-out. While the client is in the room, a room that vanishes or closes
signals the session end on the next keep-alive.
- **Check:** any game can send `CHECK` with a room code, or `--------` to check the relay server alone, and gets one
`CHECK_REPLY` with the room state and player count (the host plus the clients that joined). The game's **Check relay** button uses it.
- **Relay:** each room holds one host address and up to 16 client entries; each client entry has an ephemeral UDP
socket of its own on the relay. A client's game datagrams arrive on the relay's main socket and leave toward the host
from that client's socket. The host's game datagrams arrive on that client's socket and leave toward the client from the
relay's main socket. So the host core sees one distinct transport peer address per client and needs no change. Game
datagrams from an address the relay does not know are dropped. A room holds at most 16 client entries and the server at
most 256 in all. A room expires after 30 s without `HOST_REGISTER`, and a client entry after 20 s without `CLIENT_JOIN`
or game data. A host shows that it is waiting for the relay server until the first `HOST_STATE` arrives; a client whose
room gets no result ends after the transport time-out with a message about the relay server.
- **Punch:** on `HOST_STATE` the host sends `PUNCH` to `relay:port` for every listed client socket. That opens the host's
NAT mapping for the path the relay will use from that socket. The relay consumes `PUNCH` and forwards nothing. If the
punch came from the host's IP address, the relay sends that client's game datagrams to the punch's source address (the
host's NAT mapping for this path, which can have another port on a symmetric NAT); before a punch arrives it sends them
to the address that sent `HOST_REGISTER`.
- Room codes are 8 letters or digits; dashes and spaces in what a player types are ignored and letters are made upper
case. A different host address cannot take a room code that an active room already uses; after the host releases it,
expires or an admin closes it, any host address can open that code again (the game's **Host this room** button). The
relay keeps no state on disk, has no accounts, and game traffic is not encrypted.

**Admin tools:** start the relay with `--admin-port N` (off by default) to run a small HTTP server, bound to
`127.0.0.1` by default (`--admin-bind` changes it). `GET /status` and `GET /rooms` show rooms, client counts, blocked
codes and counters; `POST /rooms/<code>/close` (or `DELETE /rooms/<code>`) closes one room, sends `JOIN_RESULT` 3 to
its clients, and blocks the code for 30 s by default so a running host cannot reopen it at once. Add `?seconds=N` (0 to
3600; 0 leaves the code free) to change that; `POST /rooms/<code>/unblock` removes the block. A blocked host gets
`HOST_RESULT` 3. `--admin-token` or `STARSHIP_RELAY_ADMIN_TOKEN` sets a Bearer token; the server requires one for a
non-loopback admin bind. `--info-file` also writes `admin_port` when the admin server is on.

## Transport over Steam

Decided in [0004](decisions/0004-transport.md): the same interface on Steam's own reliability, without our layer. The
code is `src/port/coop/net/transport_steam.c`, in the game with `-DUSE_STEAM_RELAY=ON` (on by default with networking;
no SDK needed: the game loads the player's own Steam library at run time, `src/port/coop/ui/menu_steam.c`). The Co-op
window hosts and joins over it: the host shows its Steam name (the name in the Steam friends list; the Steam ID when
Steam has no name for it), and the other player types that Steam name in **Host's Steam name** and clicks **Join with
Steam name**; a 17-digit Steam ID in the same field joins as before (**Copy Steam ID** copies it), and the menu hands
the transport the host's SteamID (menu.c, `CoopMenu_HostSteam` and `CoopMenu_JoinSteam`). The join line names the
host by Steam name when Steam has one (`Connecting to <name> over Steam...`) and by Steam ID otherwise. Steam friends
can so join without typing a name: a Steam host creates a public Steam lobby (4 members); **Invite friends** opens
Steam's invite window for it, friends see **Join game** in their Steam friends list, and a join request
(`GameLobbyJoinRequested_t`) joins the friend's lobby, reads its owner (the host's SteamID) and leaves the lobby again
before the transport connects to that SteamID. The same lobby lets a player join by name: the host lobby carries the
data keys `starship=coop` and `hostname=<the host's Steam name>`, and a join by name (`CoopSteamFlat_FindByName`,
`CoopMenuSteam_FindHost` in menu_steam.c) requests the public lobby list filtered by `starship=coop` (worldwide, 50
results at most), picks the lobby whose `hostname` matches the typed name (ASCII letters in any case; a lobby whose
`players` data is not full first), joins it, reads its owner through the same path as `+connect_lobby` and connects
to that SteamID. While no lobby in the list matches it asks again every 500 ms for 5 s (Steam can list a new lobby a
moment after it is made); no answer at all fails after 8 s. A public Open Net room's lobby carries `starship=opennet`
instead, so a join by name does not find it (friends reach it through the Steam invite or Join game handoff). While a
Steam session is open, the menu tells Steam about it on every
tick (`CoopMenuSteam_Presence`, `CoopSteamFlat_SetPresence`, `CoopSteamFlat_LobbySetData`): the rich presence key
`status` reads `Hosting on Steam, 2 of 4 players - <version>` on the host and `In a Co-op game on Steam, 2 of 4 players
- <version>` on a client, so Steam friends see the player count and game version in their friends list (0 players
while connecting clears it, and the last backend to close clears it and shuts Steam down); the host also sets the
lobby data keys `players` (`2/4`) and `version` once Steam has created its lobby. `<version>` is the menu bar's short
version label: the release tag such as `v0.2.0-a2` for a clean release, else the 8-character build id with `-dirty`
when dirty (version_text.c, `CoopUi_VersionLabelText`).

The Steam tab's **Public games** list (`CoopSteamFlat_ListLobbies`, `CoopMenuSteam_Lobbies`) reads Steam's public
lobbies in two filtered searches, one after the other: `starship=coop` (Steam Co-op lobbies) and then, while fewer
than 16 are found, `starship=opennet` (Open Net public rooms published on Steam), each worldwide, 50 results at most;
full lobbies (`players` `n/m` with `n >= m`) and `starship=opennet` lobbies without `opennet_server` or
`opennet_room` are left out. Each public Steam lobby's host also publishes `hostid` = its own Steam ID (Steam's
`GetLobbyOwner` answers only for lobbies the player is a member of): a list entry's owner is `GetLobbyOwner` when it
is not 0, else `hostid`. Each row shows the host's Steam name (`hostname`), players (`players`, 1/4 when
missing), version (`version`, "" when missing) and, when `hostname` differs from the owner's known Steam name, the
owner's real name and the mismatch mark; an Open Net room row joins that room on the server, port and room in
`opennet_server`, `opennet_port` and `opennet_room`. A public Open Net room's Steam lobby also carries `hostname`,
`players` (`n/4`) and `version` (`CoopMenuSteam_OpenNetPresence`). The list is handed out watched:
`CoopSteamFlat_ListWatch` asks Steam for fresh lobby data (`RequestLobbyData`, every 2.5 s) and applies
`LobbyDataUpdate_t` (the `RequestLobbyData` and `RequestUserInformation` exports are optional): a lobby that fills up, closes or is gone leaves the list, a changed
player count, version or host name updates the row, and `PersonaStateChange_t` re-checks the owner's name. The
window refreshes the list in the background every 6 s while the Steam tab stays open (`CoopMenu_PublicGamesShown`).
`hostname` is the host's claim, checked against the owner's Steam persona name when Steam knows it;
`CoopMenu_JoinSteam` skips a lobby whose owner's known name differs from the typed name. The **Friends only**
choice (`gCoopSteamFriendsOnly`) creates the lobby with `k_ELobbyTypeFriendsOnly` and no `starship` marker, so it
appears in no list and no name search, only in the friends list and invites. The Steam tab's block list
(`gCoopSteamBlocked`, player-side) hides blocked hosts' rows and refuses joins to them. Only one lobby search runs
at a time: while a join by Steam name waits for Steam's answer, the list waits too.

Follow-up items 2 and 6 add a Steam friends list in the Steam tab (each friend's online state and hosting state, a Refresh button, per-friend Invite and Join) and a public Open Net handoff: while a public Open Net room is hosted the menu sets the rich presence keys `opennet_server`, `opennet_port` and `opennet_room` (plus `status` naming the room and server), creates a public Steam lobby with the same lobby data keys and publishes its `lobby` rich presence key; an invited friend who joins that Steam lobby gets the Open Net server, port and room ID from the lobby data and joins the public Open Net room directly. `CoopMenuSteam_InviteFriend` invites one friend to the lobby by Steam ID.
 With no session open, the menu's first tick asks Steam by
itself, so a request reaches a game whose
Co-op window was never opened, and the window then comes up by itself to show the join or why it failed
(`CoopMenu_Tick`, `CoopMenu_WantsEyes`); opening the window asks Steam again when the last answer was not OK. When
Steam starts the game itself (a friend's "Join game" or accepted invite while the game was not running), it passes
`+connect_lobby <lobby>`: the game reads that argument at startup, joins the lobby on its first idle ticks once Steam
is OK, reads its owner and leaves it like a join request, and brings the Co-op window up (`CoopMenu_JoinSteamLobby`,
`CoopMenuSteam_JoinLobby`, `CoopSteamFlat_LobbyJoin`); with Steam not OK the window comes up once with the Steam line
and the lobby stays pending. Peers are SteamIDs, frames go through `ISteamNetworkingMessages` on channel 0. The
app ID is the `gCoopSteamAppId` setting when that is not 0 (written to `steam_appid.txt`, even on a Steam launch); when
it is 0, Steam's own app when Steam starts the game (`SteamAppId`, no `steam_appid.txt` written), else 480 (Spacewar)
(menu_steam.h, `CoopSteamFlat_Open`). The ids are the ones in the registry, with a shorter header. There is no
checksum: a damaged frame is left to Steam, and every frame is still read as untrusted. A frame holds at most
16 + 1176 bytes.

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | Magic `0x4353` |
| 2 | 1 | `COOP_PROTOCOL_VERSION` |
| 3 | 1 | Flags. Bit 0: reliable lane |
| 4 | 2 | Message id |
| 6 | 2 | Payload size |
| 8 | 4 | Connection id, the nonce in the client's connect request |
| 12 | 2 | Sequence number of this message on its lane |
| 14 | 2 | Ack: how many reliable messages have arrived here |
| 16 | size | Payload |

The first 12 bytes keep their meaning in every version, and so does the refuse message. A frame with a bad magic or a
size that does not match is dropped unread and counted in `badDatagrams`.

The lanes promise what they promise on UDP. What differs, and why:

- **Reliable lane:** Steam resends and orders. Sequence numbers only check that: a duplicate is dropped, and a hole
  ends the connection with a timeout, because a session that restarted under us has lost messages for good. Up to 128
  messages in flight per direction, then `send` returns false; so it does when Steam's own queue is full.
- **Ack:** the count rides on every frame, so `stats.pending` means "has not arrived yet", which `session.c` waits for
  before it drops a refused client. `ACK` goes out alone when there is nothing else to send. It may be lost: the next
  frame repeats it, a ping at the latest.
- **Unreliable lane:** Steam can lose or reorder a message, and can also deliver it twice ("The same unreliable message
  may be received multiple times"), so duplicates are dropped here exactly as on UDP.
- **Which lane:** `CONNECT_REQUEST`, `CONNECT_ACCEPT`, `CONNECT_REFUSE` and `DISCONNECT` go on the reliable lane.
  Unreliable frames can overtake reliable ones and nothing resends what a client dropped, so the accept has to stay
  ahead of the host's first message, and the goodbye behind its last. `PING`, `PONG` and `ACK` are unreliable.
- **Connecting:** the client repeats `CONNECT_REQUEST` every 1000 ms until the host accepts or refuses, or the timeout
  passes: `timeoutMs`, or 20000 ms if that is 0, because Steam needs time to find a route. The host accepts every
  session, or nobody new could reach it, and keeps peers apart by SteamID and connection id. A client accepts only its
  host. Steam names the sender, so a client goes by the SteamID as well as the connection id. Connecting to an empty
  SteamID or to your own fails at once: one user cannot talk to itself.
- **Staying connected:** as on UDP, a ping every 250 ms and a timeout after 5000 ms of silence. Steam says nothing when
  a peer closes on purpose, and a session that broke stays broken until it is closed. So a link also ends with a
  timeout when Steam reports the session failed, or when a send finds it gone, and the session is then closed. That
  happens after everything that had arrived has been read, so the end still comes after the last message.
- **Goodbye:** sent once, on the reliable lane, and the session stays open: closing it would throw the goodbye away.
  Steam ends unused sessions by itself.
- **A connection the host no longer holds** gets no answer here, unlike on UDP: a dropped client ends by its time-out.
- **Lobbies and invites:** the transport itself does not provide them. The Co-op window's Steam lobbies (`menu_steam.c`, above) only hand the transport the host's SteamID, which the transport still needs; invites, the lobby data (`players`, `version`, `starship`, `hostname`) and the rich presence (`status`) use `ISteamFriends` and `ISteamMatchmaking`.

## Session handshake

The code is in `src/port/coop/session/`. All its messages go on the reliable lane.

1. When the transport reports the connection, the client sends `SESSION_HELLO` with a flags byte (bit 0: the client
   is a local split-screen pair and asks for two seats) and its identity. A client that comes back to a session it was
   in sends `SESSION_REJOIN` in its place (Recovery).
2. The host compares it with its own. On a match it answers `SESSION_WELCOME`, otherwise `SESSION_REFUSE`. Both
   carry the host's identity, so the client builds the same text the host shows: what differs, host value against
   joining player value. The welcome names the client's explicit player seat(s): `seat0`, the **session id** and
   `seat1` (0 for one player, the second seat for a split-screen pair), plus the host's identity. The session id is a
   random 64-bit number the host makes for each session it opens, outside the simulation
   (`src/port/coop/session/session_id.cpp`: the system's random source and two clocks, never the game's seeds), never
   0. It tells this session from any other on the same host and build. It is no authentication; the protocol has
   none. A pair join is refused with bit 12 (`FULL`) when fewer than two seats or two wingmen are free.
3. A refused client closes. The host drops it when the refusal is acknowledged, when the client goes, or after 3000 ms.
4. Nothing but the hello passes before the welcome. Other messages from a client that has not joined are dropped and
   counted. The host refuses a client that sends no hello within 10000 ms; the client gives up when the host does not
   answer within 10000 ms.

**Identity**, in this order:

| Size | Field |
|---|---|
| 1 + n | Build id: length n (below 48), then n bytes of printable ASCII. The git commit, `-dirty` with uncommitted changes. |
| 1 + n | Platform, same form, for example `Windows x86-64 MSVC 1944` |
| 1 + 4 r | Count r (at most 8), then the game version of each archive that has one, sorted. It is the ROM's header CRC as Torch writes it into `sf64.o2r`. |
| 4 | FNV-1a hash of the names in the simulation CVar table, in order |
| 2 + 4 c | Count c (at most 160), then each CVar's value, in table order. Floats as their bit pattern. |

The CVar table is `src/port/coop/session/sim_cvars.c`; why each CVar is there is in NOTES.md (WP-21).

## Characters

Who flies what, from [decision 0005](decisions/0005-players-and-characters.md). The code is in
`src/port/coop/session/session.c`. All three messages go on the reliable lane, after the welcome. The host holds the
roster and is the only one that changes it; a client's copy is what the host last sent.

**Roster**, four bytes, one per player: player 0 is the host. Seats are explicit, not the peer index: a client peer
owns one seat, or two adjacent seats for a split-screen pair, as named in its `SESSION_WELCOME`; a pair's seats go
and come back together. The host gives single and pair clients the first free seat(s). Before the level a pair's
seats hold `UNPICKED` (1), and every seat of every joined pair holds `UNPICKED` or a wingman.

| Value | Slot |
|---|---|
| 0 | Free |
| 1 | A client that joined and holds no character yet |
| 2 | Fox: player 0, and only player 0 |
| 3 | Falco |
| 4 | Slippy |
| 5 | Peppy |

Values 2 to 5 follow the order of `TeamId` (`include/sf64player.h`).

1. The host sends `SESSION_ROSTER` to every client that has joined, whenever the roster changes: a client joined, a
   pick was taken, a client left. A new client's first one follows its welcome. Until then a client has no roster.
2. A client sends `SESSION_PICK` with a player slot and the character it wants, in place of what it holds. The slot
   must be one the client's peer owns; a slot it does not own ends the client as a broken message. A client that has
   joined holds nothing (value 1) until then; the host gives out nothing by itself. A pair picks once for each seat;
   the slot byte in `SESSION_PICK` selects the local seat.
3. A character someone else holds, Fox included, gets `SESSION_PICK_REFUSE` to that client only. The roster stays as it
   was, the client stays connected and may pick again. A free character goes to the client, its old one is free, and
   the roster goes out. A client that picks what it already holds gets no answer, because nothing changed.
4. Before the level a client that leaves, for whatever reason, frees its slot(s) and its character(s) at once.
   Nothing is kept for it: if it comes back it is a new client, which may find the character taken. In a level a client
   whose connection was lost keeps both seats (for a pair) and their characters for a while (Recovery).
5. The host orders picks by arrival, so of two picks of one character the first one wins.
6. If the transport refuses a send because its window is full, the host tries again on the next poll, with the roster
   of that moment and the last refusal. A client can miss a roster or a refusal that way, never the last one.

What does not fit, as in the handshake:

- A message out of place is dropped and counted (`CoopSession_Ignored`): a pick before the welcome or from a refused
  client, a roster or a refusal before the welcome, any of the three in the wrong direction.
- `SESSION_PICK` that cannot be read (size other than 2, a slot its peer does not own, or a value other than 2 to 5)
  ends that client as a hello that cannot be read would: the host says goodbye and tells its game the client left with
  `BAD_MESSAGE`. The other clients see a roster without it. Its side only sees the host close, because a joined client
  takes no `SESSION_REFUSE`.
- A client ends with `BAD_MESSAGE` on a `SESSION_PICK_REFUSE` of a size other than 1 or a value other than 2 to 5, and
  on a `SESSION_ROSTER` of a size other than 4, without Fox at player 0, with Fox or a value above 5 anywhere else,
  with a wingman twice, or with any of its own seat(s) free.

Nothing here reads or writes game state. Until WP-17 the character changes nothing in the level. Picks stop at the
level start, see below.

## Level start

The host starts one level for everyone. `SESSION_LEVEL_START` goes on the reliable lane, after the welcome. The code is
in `src/port/coop/session/session.c`; what the values are is in `src/port/coop/game/level_start.c`.

1. The host's game asks for a level with what it holds now, its save included. The host turns that down while a client that joined holds
   value 1, or while a client is in the handshake, which ends within 10000 ms. Nothing changes then, and it can ask
   again. So a client never flies with nothing: nobody starts until it has picked or left.
2. When the host takes it, the level, the phase, the values, the roster and the host's save are fixed. A client that leaves afterwards does not change what the others start from, so every game comes
   to the same player count.
3. From then on nobody picks and nobody new joins. A `SESSION_PICK` on its way is dropped and counted; the client learns
   what it holds from the level start. A hello gets `SESSION_REFUSE` with bit 9, whatever its identity. A player of the
   session whose connection was lost can come back (Recovery).
4. The host sends `SESSION_SAVE`, then `SESSION_LEVEL_START`, to every client that joined, on the next poll, and tries
   again on the next one while the window is full; the level start never goes ahead of the save. Its own game hears
   of it on that poll too. Each game then enters the level from the message, the host's as well, so no game goes by
   its own history. Entering resets the audio heap, and before that each game plays its sound ahead on that frame
   until no audio reset is running, so the voice player comes back the same number of frames later on every game
   (decision 0015, proposed).
5. The save: see "Session's save" below. Start in a level's intro reads the save (`normalClear` of the level,
   `src/engine/fox_play.c`, #191), and every game holds the host's from here on, so any player's Start skips an intro
   the host has cleared, in every level of the session. Until version 7 a cleared flag at the end of this message
   stood in for it, for the first level only.

| Size | Field |
|---|---|
| 1 | Level: a `LevelId` below 20, so not versus |
| 1 | Phase: `gLevelPhase` |
| 1 | Run: which level start of the session this is. 1 for the first, one more each time the session starts a level again (Recovery); after 255 comes 1, never 0 |
| 4 | Roster, as in Characters |
| 4 v | The values, each a little-endian 32-bit integer, in the order of the table in `level_start.c`: `COOP_LEVEL_START_VALUES`, 187 now. Values 87 to 170 are what a campaign builds from level to level (the level's hit count, the total, the mission number, the planets flown with their hits, medals and team, the map's paths, the mission status, the clear flags): a level start in the middle of a campaign brings them along. Value 171 is the game mode (`src/port/coop/game/modes.h`: 0 Campaign, 1 Endless survival, 2 Boss Rush, 3 Arcade). Value 172 is the host's balance choice (`src/port/coop/game/balance.h`: 0 original balance, 1 co-op balance, which scales enemy and boss health and medal hit targets by 1.5x for 2 players, 2x for 3 and 2.5x for 4). Value 173 is shared lives (`src/port/coop/game/rules.h`: 1 shared pool, the default; 0 separate pools). Value 174 is the life count (0, the default, keeps the game's own pool size: 2 plus one per extra human when shared, 2 each when separate; 1 to 9 sets the shared pool or each human's own lives). Value 175 is friendly fire (0 off, the default; 1 half damage, rounded up; 2 full damage; human laser shots in all-range and on rails and bomb blasts hurt the other players). Value 176 is 1 when the level starts at a checkpoint, and values 177 to 186 are that checkpoint (the saved object index, hits, ground surface, all-range checkpoint, searchlight status, path progress as a float's 32 bits, and each player's own hits); all 0 otherwise (Recovery) |

Each game goes to the level by itself, as soon as it hears, and what holds them together from there on is the first
frame of lockstep, below.

What does not fit, as before:

- A second level start that `SESSION_RECOVER` did not announce, one before the welcome, and one from a client are
  dropped and counted (`CoopSession_Ignored`).
- A client ends with `BAD_MESSAGE` on a level start of another size, with a level of 20 or more, with run 0, with a
  roster that `SESSION_ROSTER` could not hold, with value 1 anywhere in the roster, with no `SESSION_SAVE` ahead of
  it, or, after its first one, with a run that is not the next (a client that came back takes any run as its first).

## Session's save

[Decision 0009](decisions/0009-vehicles-cutscenes-save.md) item 8: the host's progress is the save of the session, and
no machine writes a real save while the session runs. `SESSION_SAVE` goes on the reliable lane, from the host to each
client, just ahead of every `SESSION_LEVEL_START` (above, rule 4): once for the first level, and again each time the
session starts a level again (Recovery), with the host's progress as it stood when the host entered that level. The
session code passes it on as bytes; the game
takes it in `src/port/coop/game/save.c`.

| Size | Field |
|---|---|
| 256 | The host's `Save` (`include/sf64save.h`) as its file holds it: 254 bytes of `SaveData`, then `Save_Checksum` of them, low byte first |

1. Every game, the host's too, takes the host's progress into its save in memory when it enters the level: the planet
   bytes, the rankings and the bytes after them (`padEE`, whose first byte says the ending was seen). It keeps its own
   sound mode and volumes (offsets 0x14 to 0x17) and the two language bytes (0xEB, 0xEC), and works out the checksum
   again. Those settings are no simulation; the state hash leaves them out and hashes the rest, in region `globals`
   (`gSaveFile.planet`, `gSaveFile.ranking`, `gSaveFile.padEE`), so a copy that drifted is a desync with its name.
2. From then on no game writes its save file. Every `Save_Write` of the session runs on every game on the same frame,
   so the copies stay equal without another message.
3. When the session ends, however it ends, each game reads its own save back from its file. Then it keeps what the
   session earned ([decision 0017](decisions/0017-what-a-session-earns.md), K2; save hooks added 2026-12-19; join code,
   spectator and relay re-host in [decision 0018](decisions/0018-spectator-and-host-migration.md)): the
   planet flags the session's copy holds at the end and did not hold when this game first took it, plus every planet
   flag event the save hooks noted during the session's play (played, clear and medal from fox_map.c, fox_hud.c and
   fox_option.c; a planet the host had cleared before is earned too), ORed into its own planet bytes, and one write
   of its save file. No message: the copies are equal, so every game works out the same flags. A session that earned
   nothing this game's save lacks writes nothing; the rankings and the bytes after them are dropped.

What does not fit:

- A save of another size ends the client with `BAD_MESSAGE`. A second save before the level start, a save after it that
  `SESSION_RECOVER` did not announce, one before the welcome and one from a client are dropped and counted
  (`CoopSession_Ignored`).

## Recovery

The session survives a lost player or a desync (the owner's rules of 2026-11-11). One message cannot repair games that
have parted: their worlds differ in actors, random numbers and the audio clock, and lockstep sends only inputs. So the
recovery point is a level start: the level ends for everyone, the host sends its save and a level start again, and every
game enters the level from the host's state. The parted level is lost; the session, its players and their characters
stay. The code is `src/port/coop/session/session.c` ("Recovery" in `session.h`), and `lockstep_game.c`, `menu.c` and
`menu_game.c` on the game's side.

**What starts again.** The level the team is in. If the host's game reached a checkpoint in it, the level starts
again there, as it does after a death but with no life taken: with the host's values of the moment lockstep stopped,
and its checkpoint (the saved path progress, object index, ground and searchlight on rails; the all-range checkpoint
of Fortuna, Katina, Bolse and Andross; the hits saved there). Otherwise it starts from its start, with lives, shields,
lasers, bombs, score and the campaign's state as the host had them on entering it: the host keeps that level start
(the **restart point**), taken on the frame its game goes into a level by itself (the map's next level, a level's next
part), and the session's own first level start before that. If the games part on the map after a level, that level is
flown again, from its last checkpoint if a recovery had already started it there.

The checkpoint travels in the level start and is put in place one frame after a game entered the level, because
entering clears it (`Play_Setup`, `src/engine/fox_play.c:530`); the level's first setup, a few frames later, reads it
(`CoopLevelStart_AfterEntry`, `src/port/coop/game/level_start.c`). Not carried: what Venom 2's second part and Andross
keep of Fox beside the checkpoint (`D_ctx_80177C9C` and the values next to it, `src/engine/fox_play.c:4698`); each
game restores those from its own, as the game does.

**A recovery that does not help** ends the session as before there was one: when a desync is complete within 300
frames of a level start for the second time in a row (`SYNC_QUICK_PARTS`, `lockstep_game.c`), every game ends its
session with the desync's text and "The level started again and the games parted again at once". A client on
another save, for example, parts at frame 0 of every level start.

**In a level, on the host:**

1. A client whose connection timed out, or that sent no input for `COOP_LOCKSTEP_STALL_MS` (the host then drops it,
   `CoopSession_Kick`), keeps its slot and its character for `COOP_SESSION_REJOIN_MS`, 15000 ms. A client that says
   goodbye is gone at once: it left on purpose.
2. Whenever a client goes, and when a desync is complete (Desync check), the host sends `SESSION_RECOVER` to every
   client that is there, and its own game stops lockstep. Each game shows one line in the co-op window, which comes up
   by itself: "Player 2 lost the connection. Waiting for it to come back (15 s), then the level starts again.",
   "Player 2 left. Starting the level again together." or "The games parted. Starting the level again together."
3. Once nobody is waited for (the lost player is back, or its 15 s are over and its slot is free), the host sends
   `SESSION_SAVE` and `SESSION_LEVEL_START` with the restart point, the next run number and the roster of that moment,
   to everyone who is there, and enters the level itself. A connection in its handshake is waited for, as it may be the
   player coming back; that ends within 10000 ms.
4. With no client left and nobody waited for there is nothing to start again: the session ends as it always did, and
   the level goes on in the host's game alone.

**A client:**

5. `SESSION_RECOVER` (and a desync the client completed itself) stops lockstep; the level goes on in that game alone
   until the level start comes. From here on a save and a level start are taken again, once. If none comes within
   `COOP_SESSION_RECOVER_MS`, 40000 ms, the client ends its session ("The host did not start the level again in time").
6. A client that waits for another player's input leaves that to the host for 60000 ms (`SYNC_CLIENT_STALL_MS`, 40000 before decision 0016 part A),
   where it used to end the session after 10000 ms: the host drops the silent player, or the connection to the host
   times out.
7. A client whose connection to the host ends in a level without the host saying that the session is over (a
   time-out, or a goodbye that no handover announced) opens a new connection to the same address and sends
   `SESSION_REJOIN`. If it reaches nobody within the transport's connect time, or is refused, its session ends as
   before, with the text of how it lost the host.

`SESSION_RECOVER`, host to client, in a level:

| Size | Field |
|---|---|
| 1 | Reason: 1 a player's connection was lost and is waited for, 2 a player left or was dropped, 3 the games parted, 4 a player did not come back within the wait of a session that resumes |
| 1 | The player it is about (index 1 to 3), 0xFF for nobody |

`SESSION_REJOIN`, client to host, in place of the hello:

| Size | Field |
|---|---|
| 8 | The session id of the welcome the client got, little-endian |
| 1 | The character it flew in its first seat at its last level start (3 to 5) |
| 1 | The character of its second seat for a split-screen pair (3 to 5), 0 for one player |
| n | Its identity, as in the hello |

8. The host compares the identity as for a hello, then the id: another id, or a session without one or before its
   level, gets `SESSION_REFUSE` with bit 10 ("The host is not running the session this game was in"). A character
   nobody is waited for gets bit 9, as any late client. A pair rejoin needs both characters kept for the same peer.
9. A player who is waited for gets its explicit seats back in `SESSION_WELCOME`: the same one or two seats it had
   before, not tied to the transport peer index. The roster goes out, and the level starts again as in 3.
10. If a character is held by a client the host still counts as connected, the host drops that connection (the
    player says it is dead) and goes on as in 9. So a client that noticed the loss before the host did gets back in.
11. A client that comes back takes the welcome only if it carries the id it sent, and a pair rejoin requires a pair
    welcome (both seats present): a host that restarted has another id.

What does not fit:

- `SESSION_RECOVER` before a level is dropped and counted; one of another size, with a reason other than 1 to 4 or a
  player other than 0 to 3 or 0xFF ends the client with `BAD_MESSAGE`.
- `SESSION_REJOIN` shorter than its head or with an identity that cannot be read is refused with bit 8; one from a
  client that has joined is dropped and counted.

Not built: coming back inside a level without a restart (the inputs a client missed are gone after 64 frames), a
state snapshot from the host (decision 0002, option C), a new player joining a level that runs, and a client coming
back after its game was restarted (the session id lives in memory).

## Names

Each player can type a name in the co-op window before hosting or joining (#258). It is shown over that player's Arwing
on the other players' screens and in its row of the hits, nowhere in the game state: no game reads it, and the state
hash never sees it. The code is in `src/port/coop/session/session.c`; the game takes the names in
`src/port/coop/game/names.c`. `SESSION_NAME` goes on the reliable lane, after the welcome, both ways, with one layout:

| Size | Field |
|---|---|
| 1 | Entries n |
| n x | Entry: u8 player, u8 length L (0 to 8), then L characters |

A name holds at most 8 characters, each one of `A` to `Z`, `0` to `9`, the space, `-`, `.`, `!` and `:`, what the
game's small font draws (`sSmallChars`, `src/engine/fox_std_lib.c`), with no space at either end. Length 0 is no name.
The window takes only these, and turns lower case into upper case (`CoopSession_CleanName`).

1. A client sends its own name in one entry for its own slot, once the host has let it in, and again only when it
   changes. A client with no name sends nothing, as the host holds none for it.
2. The host holds every name and sends the whole list, one entry per slot in slot order (n = 4), to every client that
   joined whenever a name changes: a client's name came, the host's own was set, a client with a name left. A client
   that joins gets the list after its welcome if anyone has a name. A list held back by a full window goes on the next
   poll, the one that is current then.
3. A name changes nothing about the roster or the level start, and a client that leaves takes its name along. Names
   still arrive after the level start, as they are only shown.

What does not fit, as with the characters:

- The host ends a client, as for a pick it cannot have sent, on an entry for any slot but its own, a count other than
  1, a name that breaks the rule above, or bytes missing or left over. A name from a client that has not joined is
  dropped and counted (`CoopSession_Ignored`).
- A client ends with `BAD_MESSAGE` on a list of another count, its slots out of order, a name that breaks the rule, or
  bytes missing or left over.

## Players' pictures

A player can load a picture in the co-op window (`gCoopPicture`). It is shown instead of the Star Fox faces: over
that player's Arwing on the other players' screens and in its row of the hits, and as a small preview in the window.
Display only: nothing in the game state or the state hash reads it. The code is in `src/port/coop/session/session.c`
and `src/port/coop/game/avatar.c`; `SESSION_AVATAR` goes on the reliable lane, after the welcome, both ways.

The picture is `COOP_AVATAR_SIZE` x `COOP_AVATAR_SIZE` (48 x 48) RGB, row by row from the top, 3 bytes per pixel:
`COOP_AVATAR_BYTES` = 6912 bytes. The window loads PNG, JPG, BMP or GIF files, crops to the centre square and scales to
48 x 48. It goes in chunks with a 3-byte header:

| Size | Field |
|---|---|
| 1 | u8 player (0 to 3) |
| 1 | u8 chunk (0 to 6, or 0 for a clear) |
| 1 | u8 count (0 clears the picture; else `COOP_SESSION_AVATAR_CHUNKS` = 7) |
| 0 to 1024 | that chunk of the picture: bytes chunk * 1024 to (chunk + 1) * 1024 (the last chunk is 768 bytes) |

1. A client sends its own picture in chunks for its own slot once the host has let it in, and again whenever it
   changes; a clear is one message with count 0. A client with no picture sends nothing. The host reassembles the
   chunks in order, holds the picture, and shares it with every client that joined.
2. The host sends the current picture of a slot in chunks (or its clear, count 0) to every joined client whenever it
   changes: the host's own picture was set or cleared, a client's picture came or was cleared, or a client with a
   picture left its slot for good. A client that joins is owed the picture of every slot that has one, right after
   its names. A transfer held back by a full window goes on the next poll, and a change during a transfer starts the
   slot again at chunk 0. The host sends at most two chunks to a peer per poll so that other messages are not held
   behind a picture.
3. A client stores what the host sends and shows a picture only when all its chunks have arrived. A picture changes
   nothing about the roster, the level start or lockstep, and still arrives after the level start, as it is only
   shown. A slot with no picture falls back to the Star Fox face and character name.

What does not fit:

- The host ends a client, as for a name it cannot have sent, on a `SESSION_AVATAR` for any slot but its own, a bad
  count or chunk, wrong size, or chunks out of order. A picture from a client that has not joined is dropped and
  counted (`CoopSession_Ignored`).
- A client ends with `BAD_MESSAGE` on a malformed `SESSION_AVATAR` or a chunk out of place.

## Ship colors and ship models

Each player picks a ship color scheme in the co-op lobby: Standard, Crimson, Gold, Emerald, Azure, Violet, Teal,
Rose (0 to 7) or Custom (8, the player's own RGB from the full color picker), and a second accent color for two-color
vehicles (0 Match primary, 1 to 8 the same presets in order, 9 Custom accent RGB). Each player also picks a ship
model: one of the game's own ships, Arwing (0, the default), Wolfen (1), Upgraded Wolfen (2), Venom Fighter 1 (3),
Venom Fighter 2 (4), Attacker 1 (5), Bill's ship (6), Katt's ship (7) or Versus Arwing (8)
(`COOP_SHIP_MODEL_COUNT` and the table in `src/port/coop/game/ship_model.h/.c`; the same ships, in the same order,
as `SHIPS` in `tools/coop/ship_swap.py`). Every game draws each player's Arwing, Landmaster and Blue Marine in that
player's scheme with that accent (`Display_ArwingWingsFor` in `src/engine/fox_display.c` for the Arwing, the vehicle
paint in `src/port/coop/game/ship_paint.cpp`, the presets and colors in `src/port/coop/game/ship_color.c`), and a
chosen ship model in place of that player's Arwing in a level; the ship
color paints only the Arwing, as the chosen ship uses its own textures. Custom ship models stay local mod files
(`tools/coop/ship_swap.py`) and do not go on the wire. Display only: nothing in the game state, the state hash or
lockstep reads it. `SESSION_SHIP` goes on the reliable lane, after the welcome, both ways, with one layout:

| Size | Field |
|---|---|
| 10 | A client's own choice: u8 player (1 to 3), u8 scheme (0 to 8), u8 accent (0 to 9), u8 ship model (0 to 8), then the primary RGB 3 bytes, then the accent RGB 3 bytes |
| 36 | The host's list: u8 scheme for each of the 4 player slots in slot order, u8 accent for each slot in slot order, u8 ship model for each slot in slot order, then for each slot in slot order 3 bytes primary RGB and 3 bytes accent RGB (24 bytes) |

1. A client sends its own choice for its own slot once the host has let it in, and again only when it changes. A
   client that has not changed from Standard with Match primary and the Arwing sends nothing, as the host holds that
   for it; a client that changes back sends scheme 0 with accent 0 and ship model 0 so its slot goes back. The host
   holds every choice, including both RGB values and the ship model, and sends the whole list to every joined client
   whenever a choice changes: the host's own was set, a client's came, or a client with a non-default choice left its
   slot for good. A client that joins gets the list after its welcome if any slot is not Standard with Match primary
   and the Arwing. A list held back by a full window goes on the next poll.
2. A choice changes nothing about the roster, the level start or lockstep, and still arrives after the level start, as
   it is only shown. A slot that leaves goes back to Standard with Match primary and the Arwing for the others. A
   player that comes back keeps the choices the host holds for its slot.
3. The custom RGB bytes are used where the scheme is Custom (8) or the accent is Custom (9); the host holds and shares
   them with the choice either way. Palette codes (`STARSHIP-COLOR-1|primary|accent|RRGGBB|RRGGBB`), saved profiles
   and room preset codes are local menu strings and do not go on the wire.

`COOP_SESSION_SHIP_ONE_SIZE` is 10 and `COOP_SESSION_SHIP_LIST_SIZE` is 36 (`COOP_SESSION_PLAYERS * 9`, in
`src/port/coop/session/session.h`). The host holds every slot's choices in `CoopSessionShips` (`CoopSession_Ships`),
including `model[4]`.

What does not fit:

- The host ends a client, as for a name it cannot have sent, on a `SESSION_SHIP` of another size than 10, for any slot
  but its own, with a scheme above 8, with an accent above 9 or with a ship model above 8. A ship color or ship
  model from a client that has not joined is dropped and counted (`CoopSession_Ignored`).
- A client ends with `BAD_MESSAGE` on a `SESSION_SHIP` of a size other than 36, with a scheme above 8, with an
  accent above 9 or with a ship model above 8.

## Voice chat

Players can talk to each other when their ships are close, when both tick "Voice chat (proximity)" in the co-op window
(`gCoopVoice`, off by default). The code is in `src/port/coop/voice/`; `VOICE` and `VOICE_PRIVATE` go on the unreliable
lane after the welcome, and the host passes a client's packets on to the other clients (or only the private target's
client). Nothing of it is in the game state, the state hash or lockstep: packets may be lost, reordered or repeated and
only sound changes.

The Settings tab has these voice CVars:

- `gCoopVoiceInput`: the capture device name, or empty (the default) for the system default microphone. The picker
  lists System default and the capture devices SDL reports (refreshed at most once a second). A saved name that is not
  in the list shows as `name (not found)`. If opening the chosen device fails at the next session, the default
  microphone is used and the status line says so. Changing the CVar closes and reopens the capture device.
- `gCoopVoiceRadio`: 1 (the default) plays each sender's voice through the radio filter, 0 passes it unchanged.
- `gCoopVoicePushToTalk` (0 default: open microphone; 1: send only while the push-to-talk key is held), `gCoopVoicePushToTalkKey` (default `V`), `gCoopVoiceMute` (bit mask of muted player slots, bit 0 = P1) and `gCoopVoiceVolumeP1` to `gCoopVoiceVolumeP4` (each sender's own volume, 0 to 100). A muted or zero-volume sender's frames are still drained and never play. `CoopVoice_SpeakingMask()` and `CoopVoice_IsSpeaking(slot)` report the team slots whose voice is heard now: a frame counts as speaking when its peak is at least `COOP_VOICE_SPEAK_PEAK` (300); the mark lasts 400 ms after the last loud frame. The Co-op window shows `[SPEAKING]` on the speaking player's line, a level draws `P<n> SPEAKING` on the game screen, and the speaking other player's ship tag draws a green speaker mark beside the name (`view.c`, display only; no wire change).
- Follow-up items 2 and 5 add a full capture block and bandwidth reduction. While the Co-op window is open or an ImGui text field is typing, `CoopVoice_Update`'s `uiBlocked` stops ALL microphone capture (team open microphone, push-to-talk, and private radio) and all radio input; the microphone still drains so old speech is not sent, and a held key does not count as a fresh press. `gCoopVoiceGate` is a silence gate in dBFS (default -50; -80 is off): frames below the gate are not sent, with 5 frames of hold after speech. Voice frames use IMA ADPCM 4 bits per sample (164 bytes: predictor S16 LE, step index 0 to 88, reserved 0, then 160 nibble bytes, low nibble first). Each frame decodes on its own, so packet loss never breaks the next frame.
- Follow-up items 6 and 8 add a distinct private mark, radio beeps, a private-radio switch and a separate private volume. `gCoopVoicePrivate` (default 1) allows private radio; 0 refuses incoming private voice and resets the local target to OFF. `gCoopVoicePrivateVolume` (0 to 100, default 100) scales private playback independently of `gCoopVoiceVolume`, with per-slot volume and mute still applied. `CoopVoice_PrivateSpeakingMask()` reports private senders heard in the last 400 ms; the target's screen shows `P<n> RADIO -> YOU` in amber and the sender's ship tag uses an amber speaker mark. The lobby and HUD radio line also show `RADIO: <name> -> YOU` while the target hears private voice. A short local beep sounds when the sender opens or closes private talk, and when private speech starts or ends at the target. None of these beeps or markers goes over the network.
- Private player-to-player radio (protocol version 22): works in a level and in the lobby while no level has started. `gCoopVoiceRadioTargetKey` (default `T`) cycles the local private target through the other active players and OFF; holding it and pressing 1 to 4 picks that player directly. `gCoopVoiceRadioKey` (default `G`, held) talks privately to the target. On a gamepad, L3 (`L_TRIG`, left stick click) alone is team push-to-talk; L3 + D-pad left/right cycles the private target, L3 + D-pad down turns it off, and L3 + D-pad up holds private talk. L3 with a D-pad button is a radio control and does not send team voice or a quick message. Own seats, empty slots and spectators are not targets; in a level only picked characters are targets, while in the lobby an unpicked joined seat can also be targeted. The target is local only. The HUD and lobby radio line show the target's name from the session name, else the character, else `P<n>`, and the talk buttons; `RADIO: OFF` shows for 2 seconds after the target becomes OFF or invalid. A private frame goes in `VOICE_PRIVATE` (0x0084, 168 bytes): target player (0 to 3), sender player (0 to 3), sequence, reserved 0, then 164 bytes of IMA ADPCM. Transport peers are 0 to 2 on the host (peer 0 is the first client) and peer 0 on a client is the host. A client sends private voice to the host; the host checks that the sender owns the sender slot and that the target is a valid different player, then sends one copy to the target's client peer only. If the target is the host's own slot 0, the host plays it locally and sends no copy. A client accepts private voice only from the host and only when the target is one of its own seats. A target on the sender's own split-screen peer is dropped. All radio input is ignored while the Co-op window is open or an ImGui text field is typing; a key held across the close or a level start does not count as a fresh press, and the talk key must be released and pressed again to start talking. The private sequence counter is separate from the team sequence and continues across a voice close and reopen. Private frames have separate stream state from team voice, play at full volume (no distance falloff) times `gCoopVoicePrivateVolume`, with the per-slot volume and mute settings and the `gCoopVoiceRadio` filter. Only the target sees the private speaking mark and hears the private beeps. While private talk is held, the microphone is not sent to the team. Nothing enters the game state, state hash or lockstep.

A `VOICE` packet is 20 ms of 16 kHz mono IMA ADPCM (167 bytes):

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | u8 sender player (0 to 3) |
| 1 | 1 | u8 sequence number (wraps) |
| 2 | 1 | u8 reserved (0) |
| 3 | 4 | ADPCM state: predictor S16 little-endian, step index (0 to 88), reserved (0) |
| 7 | 160 | 320 4-bit codes, low nibble first |

A `VOICE_PRIVATE` packet has the same 164-byte ADPCM body after its 4-byte header (168 bytes): target, sender, sequence, reserved 0.

1. A client sends its microphone packets to the host with its own player slot as sender; the host sends its own to
   every joined client. Only while a level or the lobby runs, only while the option is on, and never while the Co-op
   window is open or a text field is typing; otherwise the microphone is not sent (the devices are closed when no
   session runs). Frames below the silence gate (`gCoopVoiceGate`) are not sent.
2. The host accepts a client's packet only with the sender of that peer's slot, plays it for itself, and passes it on
   unchanged to every other joined client. A client accepts packets only from the host, and only with another
   player's slot as sender.
3. Each game plays a sender's frames in sequence through a jitter buffer of 8 frames, skipping one that never came.
   With `gCoopVoiceRadio` on, each decoded frame goes through the in-game comms filter before the volume
   (`CoopVoice_RadioFrame`, `voice_filter.c`): a band-pass from about 450 Hz to 2.8 kHz, a presence boost around
   1.4 kHz, soft overdrive (`tanh`, drive 2.4, scaled to 0.86 of full scale), level-gated static, 8 kHz
   sample-and-hold and quantisation to 1/24 steps for the thin, compressed Star Fox 64 radio-call sound. The filter
   runs on the machine that hears the voice, on each sender's stream
   separately; its state is cleared at a sender's first frame and after a 600 ms gap. The packets hold unfiltered
   ADPCM of the 16 kHz voice. The volume follows the distance in the level between the sender's ship and the local
   player's ship:
   `CoopVoice_GainForDistance` gives full volume up to `gCoopVoiceNear` (default 200 world units), fades smoothly to
   zero at `gCoopVoiceFar` (default 800), and is zero for a parked or downed ship, outside co-op, and in the lobby.
   `gCoopVoiceVolume` (0 to 100) scales it. A frame older than 600 ms without a successor starts the sender over.
4. A malformed packet (wrong size, sender or target above 3, sender equals target, reserved not 0, step index above
   88, or codec reserved not 0) is dropped; it ends nothing. Nothing here uses the reliable lane.

## Text chat

Players can type short text messages in the Co-op window while a session is open. The message shows in every player's
Co-op window and, while a level runs, the last two messages are drawn on the game's screen for 10 seconds each. Display
only: nothing of it is in the game state, the state hash or lockstep. The code is in `src/port/coop/chat/`
(`chat.c` holds the packet, the history and the screen lines; `ui/chat_game.c` draws them on the game's screen and
`ui/menu_window.cpp` shows the input). `CHAT` goes on the reliable lane after the welcome, both ways:

| Size | Field |
|---|---|
| 1 | u8 sender player (0 to 3) |
| 1 | u8 length L (1 to 96) |
| L | the UTF-8 characters |

Follow-up item 11 adds a fourth quick message, `Watch out!` (`COOP_CHAT_QUICK_WATCH_OUT`, D-pad Down), after `Help!`, `Nice shot!` and `Thanks!`. In a level, holding Q shows a small quick radio panel and keys 1 to 4 send the four quick messages; the panel and the quick texts use the same CHAT messages as typed text.

A message holds at most 48 characters (Unicode code points), and at most 96 bytes in UTF-8, with one space between
words and none at either end. A character is the space, a printable ASCII character (`0x21` to `0x7E`), or one of the
accented Latin letters and inverted punctuation (`¿`, `¡`, `ß`) of `src/port/coop/chat/chat_font.c`; lower case and
capitals are different characters and both stay as typed. The game's small font draws its ROM characters
(`sSmallChars`, `src/engine/fox_std_lib.c`); `Graphics_DisplaySmallText` draws the other characters with the extra
glyphs of `chat_font.c`. The window takes only these characters in either case, up to the limits, as it is typed;
`CoopChat_Clean` keeps the case, turns any other character into the space between two words (or drops it at either
end) and cuts at the limits. `L` is the byte length of the UTF-8 text, so a message with accented letters is longer
than its number of characters. Protocol version stays 13: the layout is the same, and an older build drops a message
that is longer than 48 bytes or has a character it does not know.

1. A client sends a message to the host with its own player slot as sender. The host sends its own messages to every
   joined client. A message sent with nobody else in the session stays in its sender's window.
2. The host accepts a client's message only with the sender of that peer's slot, adds it to its own window and passes
   it on unchanged to every other joined client. A client accepts a message only from the host and only with another
   player's slot as sender; it never takes back its own message.
3. The speaker's name from the session (or `P2` for a player without a name) is stored with each line when it is
   added, so a line keeps its speaker if that player leaves or the slot is used again. The window shows the name and
   the text, keeping the last 8 messages and showing the last 3. On the game's screen the last two messages sent or
   received less than `COOP_CHAT_SHOW_MS` (10000 ms) ago are drawn as `NAME: TEXT`, wrapped to 304 pixels in at most
   two lines each (a message too long for two lines ends in `..`), just below the top HUD band while
   `gGameState == GSTATE_PLAY`. The box is drawn by the game like the wait line (`chat_game.c`).
4. A malformed message (wrong size, sender above 3, an empty or too long text, a character or space out of place) or a
   message with the wrong sender for its peer is dropped; it ends nothing.

## Lockstep

[Decision 0002](decisions/0002-sync-model.md): every client runs the whole game, and only inputs travel. The code is
`src/port/coop/sync/lockstep.c`, and `lockstep_game.c` connects it to the game. A session of one player has no lockstep.

**Frames.** Frame 0 is the first frame in `PLAY_UPDATE` after a level start, on every client. From then on every game
frame is a lockstep frame, on the map too, until the session ends or starts a level again (Recovery), where the count
starts at 0 again.

**Run.** Every sync message (`SYNC_INPUT`, `SYNC_HASH`, `SYNC_DESYNC`) carries one byte in front of the fields given
below: the run number of the level start it belongs to. A message of another run is dropped and counted, never the
end of anything: what was sent in the level before a restart is not for the level after it. Frame F runs on a client once it holds every
player's input for F. Without them nothing of the frame runs, no game frame and no audio frame, and the last frame is
drawn again so the window stays alive. Each client counts by itself; no message says what frame anyone is on.

**Input.** What a client's local controller did on its frame F is that player's input for frame F + delay. The delay is
`COOP_LOCKSTEP_INPUT_DELAY`, 3 frames, 100 ms at the game's 30 frames a second, and fixed for a session. A player's first
`delay` frames are empty and go out like all others, so nobody runs frame 0 before everyone has reached it. An input is
the pair the sender's player used, as in `src/port/coop/game/input.h`: `hold` and `press`.

**Who sends what.** Clients only talk to the host. A client sends its own frames, and the host passes each player's frames
on to everyone else, so the host's own input takes one hop and another client's takes two.

`SYNC_INPUT` goes on the unreliable lane, because a resend timer would hold every frame behind a lost datagram. Each
message repeats everything the other end has not confirmed. It goes out once per frame and when something new came in
for another client, and at least every `COOP_LOCKSTEP_RESEND_MS`, 30 ms, also while a frame waits.

| Size | Field |
|---|---|
| 4 x 4 | For each of the 4 players, the first frame the sender does not hold: this confirms everything before it |
| 1 | Blocks b |
| b x | Block: u8 player, u32 first frame, u8 count c (1 to 32), then c frames |

A frame is 8 bytes, hold then press, each as u16 buttons and s8 stick x and y. All numbers are little-endian. A receiver
keeps what it lacks and skips what it holds, so a block may overlap what came before, and a repeated or late datagram
changes nothing.

**Pause.** Any player can pause, by the owner's decision on #12. There is no message of its own: a pause is a Start press
in `SYNC_INPUT`, and that already reaches everyone stamped with its frame. Every client tests every player's press on that
frame (`CoopPlayers_PausePressed`), so all of them pause on the same frame, and Start from any player resumes on one. A
message apart from the input would need its own way of agreeing on a frame. What the pause menu does next stays on player
0: its cursor reads player 0's pad, as do retry and quit. The other team-wide inputs stay on player 0 too.

**End.** Every frame needs every player, so a level cannot go on when one player goes. The session starts it again
for those who stay (Recovery), and ends for everyone where nobody is left to start it with. Then the level goes on
in each game, with the local player on its controller and the others idle: that is the choice `Leave` already had
(#126).

- A client that leaves or times out: the host starts the level again with the other clients, or waits for the lost
  one. With no other client the host ends the session, and says who left.
- The host that leaves: the client sees the session end. The host whose connection times out: the client tries to
  come back, and its session ends when it reaches nobody.
- `COOP_LOCKSTEP_STALL_MS`, 10000 ms, with no frame and no input from a player, on a connection that stays up: the
  host drops that player as a lost one and names it; a client leaves that to the host for 60000 ms. Before frame 0 it
  is `COOP_LOCKSTEP_START_MS`, 60000 ms, as a slow PC may still be loading.
- The player reads why in the co-op window, which comes up by itself. So it does while a frame has waited for more than
  a second.

What does not fit:

- `SYNC_INPUT` of the wrong size, for a player who is not in the level, from a client for anyone but itself, to a client for
  itself, with a count of 0 or above 32, with a gap, or reaching further than `COOP_LOCKSTEP_RING` frames ahead of the
  frame that runs next: the receiver ends the session.
- Before this game has reached frame 0, a `SYNC_INPUT` is dropped, and it comes again.

Rollback is under "Later" in ROADMAP.md.

## Desync check

WP-23, [decision 0002](decisions/0002-sync-model.md): every client hashes its state on every lockstep frame, before the
frame runs (`src/port/coop/sync/state_hash.c`, the same hash the test tools log), and the clients compare. The code is
`src/port/coop/sync/desync.c`, and `desync_game.c` connects it to the game, from `lockstep_game.c`. Nothing here writes
game state, reads a clock inside the simulation or holds a frame: a late or lost hash leaves a frame unchecked, never
held. Co-op off runs no hash, and a session with no desync hashes as before.

**Hashes.** The hash of frame F is the state after frame F - 1, as in the hash log. Each game keeps its last 64 frames
(`COOP_DESYNC_RING`), with the hash of every region and a dump of the bytes hashed. Every `COOP_DESYNC_PERIOD`, 10,
frames it sends `SYNC_HASH` with the totals of the last 10 frames to the games it talks to: a client to the host, the host
to every client. So a client is compared with the host, and the host with each client, as inputs travel. Why 10: hashing
is per frame, as the decision says, and the message is what has a cost. One message a frame would double lockstep's
datagram rate for 8 bytes of payload; every 10 frames the totals go out in one datagram, and a desync is still named
within a third of a second plus a round trip. 64 frames of ring hold what the slowest client can still ask about: a peer
at most `COOP_LOCKSTEP_MAX_DELAY`, 16, frames ahead when its batch leaves, plus the batch, plus a resend or two.

`SYNC_HASH` goes on the reliable lane, in order, so no batch is lost and the first differing frame is the first one. A
receiver compares every total with its own for that frame. A frame it has not run yet waits in the message, four messages
deep per peer; a frame it no longer holds counts as unchecked, never as a desync.

| Size | Field |
|---|---|
| 4 | First frame |
| 1 | Count c (1 to 32) |
| 8 c | The total hash of each frame, little-endian u64 |

**The desync.** The first frame whose totals differ is the desync, found by both sides of it: the host from the client's
batch and the client from the host's, and whichever games find it, or hear of it, send `SYNC_DESYNC` with their own
hash of that frame, region by region, on the reliable lane. A game that receives one before it found the desync itself
takes the frame and the pair from it, as a third player does. For a game in the pair the desync is complete once the
other side's hash has come, or `COOP_DESYNC_GRACE_MS`, 1000 ms, after its own went out; a game outside the pair waits
the grace out. Then the game writes its report and its co-op log names the frame, the level and its mode, the two
players, the regions and the report's path, and the session starts the level again (Recovery).

| Size | Field |
|---|---|
| 4 | Frame |
| 1 | Sender's player index |
| 1, 1 | The pair: the two players whose totals differed, in order |
| 1 | Flags: bit 0, the sender still held the frame, so its hashes below are real |
| 4 | The sender's game state, level, level mode and play state at that frame, u8 each |
| 8 | The sender's total hash |
| 8 x 12 | One hash per region, in the order of `CoopHashRegion` |

**The report** is `coop-desync-<frame>-player<n>.txt` in the game's own folder, where its config and saves are, one per
game: both games' identity as the handshake had them (build, platform, ROM, CVar count), the frame, the pair, the regions
that differ, both sides' hashes, and a dump of this game's state at that frame as hashed, pointers normalised, in named
chunks (`gActors[59]`, `gPlayer[1]`, `gLifeCount[0]`). `python tools/coop/desync_report.py diff <a> <b>` reads two and
names the first value that differs. Nothing personal goes in. The layout is `src/port/coop/sync/desync_report.c`.

**The first field that differs (#189).** Once the desync is complete, each game of the pair sends the other its dump of
the frame, the bytes its hash ran over, as `SYNC_DUMP` on the reliable lane, at most 16 parts per frame. The game that
holds both finds the first difference as `desync_report.py diff` does (regions in order, in each the chunks in order,
the first chunk whose bytes differ) and writes one line, category `desync`, into its co-op log and behind its report
as a comment:

`first difference at frame 2000, players 1 and 2: players: gPlayer[1] differs in 1 of 1264 bytes, first at +116: b3 vs
b2; word at +116: 0x444844b3 vs 0x444844b2`

The lower player's value comes first, so both games write the same line, and the log's stream puts each into both
folders. A game that held no dump of the frame says so in one message, and the line then names it; if the other dump
does not come within `COOP_DESYNC_DUMP_MS`, 8000 ms, or the session goes first, the line says that. A third game sends
and compares nothing. The exchange names its own run and frame, so it goes on while the level starts again. The code is
`src/port/coop/sync/desync_dump.c`, connected in `desync_game.c`.

| Size | Field |
|---|---|
| 1 | Run of the level start the desync was in (not a prefix as on the other sync messages: this is the message's own) |
| 4 | Frame |
| 1 | Sender's player index |
| 2 | Part, from 0 |
| 2 | Parts; 0 means the sender holds no dump of that frame |
| 4 | Size of the whole stream, at most 2 MiB |
| up to 1150 | This part's bytes: every part but the last is full |

The stream is, for each chunk of the dump in the order hashed: u8 region (`CoopHashRegion`), u8 name length n (at
most 96), the name, s32 index (-1 for a single value), u32 size, the bytes.

**What the session does after a desync: it starts the level again** (Recovery), since 2026-11-11. Until then it ended:
playing on would have each player in a different game that looks like one, and there is no repair inside a level until
host correction (option C of decision 0002) exists. The check is as strict as it was: every frame, every region.

What does not fit:

- `SYNC_HASH` of the wrong size, with a count of 0 or above 32, on a link nobody is on; `SYNC_DESYNC` of the wrong size,
  from a client for anyone but itself, with a pair of one player or of a player who is not in the level: the receiver
  ends the session.
- Before this game has reached frame 0, both are dropped.
- `SYNC_DUMP` of another run, frame or player than the receiver's own desync names, shorter than its head or longer
  than 1164 bytes, is dropped. A stream above 2 MiB, a part count that does not fit the size, a part out of order or
  of the wrong size is refused: nothing more is taken, and the line says that the dump could not be read. Neither ends
  anything.

## Resume

Decision 0016 part A: a player whose connection is lost and whose game is alive comes back into the level where it
stood, instead of the level starting again. On by default (`CoopSession_SetResume`, the owner's call); off with
`SF64_COOP_TEST_NO_RESUME=1`, which the scenarios of the lost player of `lockstep_test.py` set. The code is `session.c`
(the slot and the wait), `lockstep_game.c` (`SYNC_RESUME`, `SYNC_RESUMED`), `lockstep.c` (`CoopLockstep_Reopen`) and
`menu.c` / `menu_game.c`.

1. **The wait.** A client whose connection times out, or that sends no input for `COOP_LOCKSTEP_STALL_MS` (10 s), keeps
   its slot and character for `COOP_SESSION_RESUME_MS`, 30000 ms (15000 without resume). Nothing starts again meanwhile:
   no `SESSION_RECOVER`. Every game stops where it is, since a frame needs every player's input; the others' window
   says whom they wait for (`CoopSyncGame_Waiting`), the host's says "Player N lost the connection. Waiting for it to
   come back (30 s)." The host's stall check leaves an away player alone.
2. **A game that lost its host** keeps its lockstep standing, waiting for the host's input, while it tries to come
   back; it does not stop lockstep (`recover`) as it did. A try that reaches nobody is made again while the host still
   keeps the slot. A client that did not drop waits `SYNC_CLIENT_STALL_MS`, 60000 ms, for all this before it ends its
   session; a session that came back takes `SESSION_RECOVER` and can start a recovery as one in a level.
3. **Coming back.** The client sends `SESSION_REJOIN` as before. If it lands in the slot it had (the games number their
   players by slot) and no recovery is under way, the host's JOINED event has `resume` and the host sends
   `SYNC_RESUME` (reliable, no run in front: the run is in it) with its run and frame. The client answers
   `SYNC_RESUMED`: 0 if its game is in that run, within half of `COOP_LOCKSTEP_RING` (32) frames of the host's, and no
   repair is under way; otherwise 1. A 0 on both sides reopens the lockstep link (`CoopLockstep_Reopen`: what the peer
   confirmed is forgotten, except its own stream, which the host holds whole) and the frames flow again; nothing else
   is sent. A rejoin while a recovery is under way does not resume; the level starts again as before.
4. **When it does not go on.** A 1, no answer within `COOP_SYNC_RESUME_MS` (5 s), a loss that is not answered within
   the wait (`SESSION_RECOVER` reason 4, "Player N did not come back. Starting the level again together."), or the
   last player gone with nobody else left (the owner ends the session, as before): the level starts again.

What does not fit: `SYNC_RESUME` from a client or of another size, and `SYNC_RESUMED` of another size, are dropped
(`SYNC_RESUMED` also when no `SYNC_RESUME` was sent or of another run). A repair under way when a player is lost ends
by its time limit and the level starts again.

## Repair

Decision 0016 (Proposed): a desync is put right where it is, instead of starting the level again (Recovery), if the
games can. The host decides; the code is `src/port/coop/sync/repair_game.c`, the restore is `CoopStateHash_Restore`
(`state_hash.c`). Off with `SF64_COOP_TEST_NO_REPAIR=1`.

1. **The offer.** The desync check names a desync (above). The host, if it has not repaired within
   `COOP_REPAIR_SPACING` (300) frames or `COOP_REPAIR_MAX` (8) times in this run and the level is past frame
   `COOP_REPAIR_MIN_FRAME` (60), sends every client `SYNC_REPAIR` on the reliable lane: the barrier `B`, which is its own
   frame now plus the input delay, two desync periods and `COOP_REPAIR_LEAD` (30) frames, and the frame of the desync.
   Otherwise it recovers as before. A client that finds the desync itself waits `COOP_REPAIR_OFFER_MS` (3000) for the
   offer, and recovers as before if none comes.
2. **The barrier.** Every game runs on to `B` and holds there, before the frame runs, which is where the hash of `B` is
   taken. A game that is past `B` when the offer comes answers `SYNC_REPAIRED` with result 1.
3. **The state.** The host takes the dump of its own state at `B` (the bytes the hash runs over) and sends it to each
   client as `SYNC_STATE`: the message and stream of `SYNC_DUMP` (run, frame `B`, sender 0, part, parts, size, bytes),
   at most 16 parts per frame and client, on the reliable lane.
4. **The write.** A client that has the whole stream writes it through the same traversal that hashes the state:
   a chunk that is equal already is left alone, a chunk that differs is written into the variable it came from, with the
   fields the hash clears (object pointers, what follows the camera) left as this game has them and an object whose id
   differs given the pointers the game sets for that id. A chunk that cannot be written (a pointer outside the hashed
   arrays, an effect 394 that has to be made, a value with no variable), a chunk missing on either side or one of another
   size refuses the repair. The stream is checked on a copy first, and written only if every chunk fits, so a refusal
   changes nothing; the values that say which part of the game this is (`gGameState`, `gPlayState`, `gLevelMode`,
   `gCurrentLevel`, `gCamCount`) are never written, they have to be equal. The client answers `SYNC_REPAIRED` with the
   hash of its state now and a fingerprint of what the object pointers stand for (`CoopStateHash_PointerPrint`: for every
   object in use, whether `action`, `draw` and `hitbox` are what the game sets for its id, and the hitbox's boxes), since
   the hash clears those pointers.
5. **The end.** The host waits for every client. All written and every hash and pointer fingerprint the host's own: the desync check starts over
   from `B` on every game (frames before `B` are not compared any more, in what peers sent before or send after) and the
   frame runs. A refusal, another hash, or `COOP_REPAIR_MS` (10 s) without an answer: the level starts again as in
   Recovery. A report of the desync is written either way, and one line in the co-op log and the co-op window.

A game past the barrier says so at once, whatever input it waits for. **Trust:** a client writes what the host sends
into its own state, so the host can now put any value into any hashed variable (before, it could only send pad input).
The restore checks sizes, array offsets and the object ids it reads, not the meaning of every field; a session is
between people who chose to play together (decision 0002).

What does not fit: `SYNC_REPAIR` from a client or of another size, `SYNC_REPAIRED` from the host or of another size, end
the session. `SYNC_STATE` of another run or frame, or when no offer was made, is dropped.

## Co-op log

#172: every game writes a log of the session into its own folder, `coop-log-<session start>-player<n>.txt`, and streams
its lines to every other player, so every folder ends up with one file per player. The code is `src/port/coop/log/`;
`session.c` drives it from its poll, and `tools/coop/coop_log.py` merges the files into one timeline. A line is
`YYYY-MM-DD HH:MM:SS.mmm <lockstep frame or -> <level or -> <category> <text>`.

`DIAG_LOG` goes on the reliable lane, after the welcome, and nothing waits for it:

- A client sends its own lines to the host; the host writes what it gets into that player's file and passes it on to
  its other clients with the origin byte of the sender, so a client takes the origin from the message and a host from
  the peer it came from. A batch holds whole lines of one origin, at most 1176 bytes in all.
- At most one batch per peer every 50 ms (`COOP_LOG_SEND_MS`), and none while that peer has 32 or more reliable messages
  in flight (`COOP_LOG_MAX_PENDING`): the window is 128, and `SYNC_HASH` and the session's own messages come first. So a
  slow or lost peer costs log lines, never a frame.
- Lines queued for a peer wait in 32 KB per peer. A line that finds the queue full is dropped and counted, and the next
  batch that leaves is followed by a line that says how many; what is still queued when the session closes gets one more
  send and is then dropped, counted in the `log closed` line.
- A batch that cannot be read (size, origin out of range, the receiver's own index as origin) is dropped and counted,
  never the end of a session: a log is not worth one. Bytes outside printable ASCII become `?`.
- Before a line is written or sent, the home folder becomes `~`, the user name `<user>` and any IPv4 address `<ip>`.
  Nothing in the log names a peer's address: a player is "player 2".

## Handover

#189: before a game closes a session, it hands its desync report and the rest of its co-op log to every player still
connected, and takes theirs, so every folder ends with every player's report next to every player's log and
`desync_report.py diff` runs in one folder. The rules are `src/port/coop/sync/handover.c`; `handover_game.c` connects
them to the session, from `menu_game.c` and the test join driver. `HANDOVER` goes on the reliable lane of the session's
own connection, and its first byte is the kind:

| Kind | Size | Fields |
|---|---|---|
| 1 `BEGIN` | 2 | u8 reason: 1 the player left, 2 the session cannot go on in the sender's game, 3 the sender answers a `BEGIN` |
| 2 `FILE_START` | 7 + n | u8 file (0 to 3), u32 size (1 to 2 MiB), u8 name length n (1 to 48), the name |
| 3 `FILE_DATA` | 7 to 1156 | u8 file, u32 offset, 1 to 1150 bytes of the file |
| 4 `DONE` | 2 | u8 files sent |
| 5 `BYE` | 1 | none: the sender's last log line has gone out |

1. A game that ends a session while a peer is still connected (a desync, a stall, a lost player, Leave) sends that peer
   `BEGIN`, its desync report of this session in parts and `DONE`, without waiting for anything. The co-op log is sent
   as fast as the window takes it from here on, ahead of the files.
2. A game that receives `BEGIN` while its session runs ends it too, with a text that names the sender, and does the same.
   A client's only peer is its host. A host before the level answers a client's `BEGIN` with `DONE` and `BYE` and goes
   on with the others, and so does a host in a level while another client is there: the level then starts again for
   those who stay (Recovery). A second `BEGIN` changes nothing.
3. Once `DONE` came from every peer, a game writes `session closed`, lets the log drain and sends `BYE`. It closes the
   connection once `BYE` came from every peer and all it sent is acknowledged, a peer that went is waited for no more,
   and after `COOP_HANDOVER_MS`, 8000 ms, it closes whatever stands. It pumps SDL's events while it waits. So both sides
   do the same in either order, and the lines up to `session closed` reach the other side.
4. A received file goes into the game's own folder under its name, through `<name>.part` and a rename; no folder is
   made. The name has to be exactly what `desync_report.c` writes for the sender's own player, which the receiver takes
   from the session, never from the message: `coop-desync-<frame>-player<n>.txt` or `...-player<n>-<k>.txt`, frame
   below 2^32 without a leading zero, k 2 to 9. So no name holds a path, and none is the receiver's own.
5. At most 4 files per peer, 2 MiB each, 4 MiB from all peers together. A file with a name or size out of bounds, a part
   out of place or beyond its size, or a file not whole at `DONE` is refused; a message that cannot be read is dropped
   and counted. Neither ends anything: the session ends as it was going to.

Nothing is passed on: with three players a client gets the host's report, the host everybody's.

## Id ranges

| Range | Area |
|---|---|
| 0x0000-0x000F | Transport and handshake (hello, version, ping, disconnect) |
| 0x0010-0x003F | Session and lobby |
| 0x0040-0x007F | Sync: inputs, frame acks, state hashes, snapshots |
| 0x0080-0x00BF | Game events that are not part of the sync model (chat, pause requests) |
| 0x00C0-0x00EF | Debug and test harness |
| 0x00F0-0x00FF | Reserved |

## Registry

| Id | Name | Direction | Fields | Added in |
|---|---|---|---|---|
| 0x0000 | `CONNECT_REQUEST` | client to host | none; the connection id field carries the client's nonce | WP-20 |
| 0x0001 | `CONNECT_ACCEPT` | host to client | none | WP-20 |
| 0x0002 | `CONNECT_REFUSE` | host to client | u8 reason: 1 host full, 2 other protocol version | WP-20 |
| 0x0003 | `DISCONNECT` | both | none | WP-20 |
| 0x0004 | `ACK` | both | none; sent when there is no other datagram to carry the ack | WP-20 |
| 0x0005 | `PING` | both | u32 sender's clock in ms | WP-20 |
| 0x0006 | `PONG` | both | u32 the clock value from the ping | WP-20 |
| 0x0010 | `SESSION_HELLO` | client to host | u8 flags (bit 0: split-screen pair asks for two seats), identity | WP-21, item 8 |
| 0x0011 | `SESSION_WELCOME` | host to client | u8 first seat (1 to 3), u64 session id, u8 second seat (0, or 1 to 3 for a pair), then the host's identity | WP-21, Recovery, item 8 |
| 0x0012 | `SESSION_REFUSE` | host to client | u32 reasons: bit 0 build, 1 ROM, 2 CVars, 3 platform, 8 the hello could not be read, 9 a level has started (WP-24), 10 not the session the client was in (Recovery), 11 the room is closed to new players, 12 the room is full (follow-up items 2 and 4); 0 means no hello in time. Then the host's identity. | WP-21 |
| 0x0013 | `SESSION_PICK` | client to host | u8 player slot owned by this client, u8 character asked for (3 to 5; 2 is refused as taken) | WP-34, item 8 |
| 0x0014 | `SESSION_PICK_REFUSE` | host to client | u8 character asked for (2 to 5). The only reason is that someone else holds it. | WP-34 |
| 0x0015 | `SESSION_ROSTER` | host to client | u8 for each of the 4 players, see Characters | WP-34 |
| 0x0016 | `SESSION_LEVEL_START` | host to client | level, phase, run, roster and values, see Level start (the cleared flag of version 7 is gone) | WP-24, #191, Recovery |
| 0x0017 | `SESSION_SAVE` | host to client | the host's `Save`, 256 bytes, just ahead of every level start, see Session's save | decision 0009 item 8 |
| 0x0018 | `SESSION_NAME` | both | entries of u8 player, u8 length (0 to 8), the characters: a client's own name, the host's list of all four, see Names | #258 |
| 0x0019 | `SESSION_REJOIN` | client to host | u64 session id, u8 first character, u8 second character (0 for one player), identity: a player of the session comes back, see Recovery | Recovery, item 8 |
| 0x001A | `SESSION_RECOVER` | host to client | u8 reason (1 to 5; 5 is a late join), u8 player or 0xFF: the level is going to start again, see Recovery | Recovery |
| 0x001B | `SESSION_AVATAR` | both | u8 player, u8 chunk, u8 count (0 clears, else 7 chunks), then up to 1024 bytes of the 48x48 RGB picture (6912 bytes), see Players' pictures | avatars |
| 0x001C | `SESSION_SHIP` | both | client to host: u8 player (1 to 3), u8 scheme (0 to 8), u8 accent (0 to 9), u8 ship model (0 to 8), 3-byte primary RGB, 3-byte accent RGB (10 bytes); host to client: 4 schemes, 4 accents, 4 ship models, then for each slot 3-byte primary RGB and 3-byte accent RGB (36 bytes), see Ship colors and ship models | ship colors and ship models |
| 0x001D | `SESSION_REMOVE` | host to client | u8 reason (0: the host removed this player), see Room controls | follow-up item 4 |
| 0x001E | `SESSION_READY` | both | host to client: 4 ready bytes (0 or 1), 4 partner bytes (slot or 0xFF), 1 flags byte (bit 0: ready check is on); client to host: 4 ready bytes, its own seats 0 or 1 and the other seats 0; see Ready check | follow-up item 9 |
| 0x001F | `SESSION_ROOM` | host to client | 58 bytes: u8 balance, u8 shared lives, u8 lives, u8 friendly fire, u8 max players, u8 late join, u8 ready check, u8 mode, u8 start level, u8 countdown (0 none, else seconds left 1 to 3), 24-byte mode name, 24-byte start level name (NUL-padded ASCII), see Lobby room info | lobby |
| 0x0040 | `SYNC_INPUT` | both | u8 run, then frames of each player, see Lockstep | WP-22 |
| 0x0041 | `SYNC_HASH` | both | u8 run, then the total state hash of the last 10 frames, see Desync check | WP-23 |
| 0x0042 | `SYNC_DESYNC` | both | u8 run, then the sender's hash of the first differing frame, region by region, see Desync check | WP-23 |
| 0x0043 | `SYNC_DUMP` | both | a part of the sender's dump of the desync frame, see Desync check | #189 |
| 0x0044 | `SYNC_REPAIR` | host to client | u8 run, u32 barrier frame, u32 frame of the desync: the games hold at the barrier and the host sends its state, see Repair | #267 |
| 0x0045 | `SYNC_STATE` | host to client | a part of the host's state at the barrier frame (the stream of `SYNC_DUMP`), see Repair | #267 |
| 0x0047 | `SYNC_RESUME` | host to client | u8 run, u32 frame: the player came back, can its game go on at that frame, see Resume | #267 |
| 0x0048 | `SYNC_RESUMED` | client to host | u8 run, u8 result (0 yes, 1 no), u32 frame, see Resume | #267 |
| 0x0046 | `SYNC_REPAIRED` | client to host | u8 run, u8 result (0 written, 1 refused), u64 hash of the state now, u64 fingerprint of the object pointers, u32 barrier frame, see Repair | #267 |
| 0x0080 | `HANDOVER` | both | u8 kind (1 `BEGIN`, 2 `FILE_START`, 3 `FILE_DATA`, 4 `DONE`, 5 `BYE`), then its fields, see Handover | #189 |
| 0x0081 | `VOICE` | both | u8 sender player (0 to 3), u8 sequence, u8 reserved (0), then IMA ADPCM 20 ms frame: predictor S16 LE, step index, reserved 0, 160 nibble bytes (167 bytes), see Voice chat | voice chat |
| 0x0082 | `CHAT` | both | u8 sender player (0 to 3), u8 length L (1 to 96), then L UTF-8 bytes, see Text chat | text chat |
| 0x0083 | `CALLOUT` | both | u8 sender player (0 to 3), u8 actor index in `gActors` (0 to 59): mark the sender's current target, see Target callout | follow-up item 6 |
| 0x0084 | `VOICE_PRIVATE` | both | u8 target player (0 to 3), u8 sender player (0 to 3), u8 sequence, u8 reserved (0), then IMA ADPCM 20 ms frame: predictor S16 LE, step index, reserved 0, 160 nibble bytes (168 bytes); host sends one copy to the target's client peer only, see Voice chat | private radio |
| 0x00C0 | `TEST_RELIABLE` | both | test pattern, only sent by `coop_net_test` | WP-20 |
| 0x00C1 | `TEST_UNRELIABLE` | both | test pattern, only sent by `coop_net_test` | WP-20 |
| 0x00C2 | `TEST_DONE` | both | none, only sent by `coop_net_test` | WP-20 |
| 0x00C3 | `TEST_SESSION` | both | the text `session test`, only sent by `coop_session_test` | WP-21 |
| 0x00C4 | `DIAG_LOG` | both | u8 origin player (0 to 3), u8 flags (0), then lines of that player's co-op log, each ending in `\n`, see Co-op log | #172 |

## Follow-ups (2026-12-19)

- **Late join.** When the host session has `lateJoin` on and the level has started, a new `SESSION_HELLO` is accepted
  if the room is not closed or full and a wingman is free. The host assigns the first free wingman (Falco, Slippy,
  Peppy), sends the new client `SESSION_SAVE` and `SESSION_LEVEL_START`, and sends the existing clients
  `SESSION_RECOVER` with reason 5 (`LATE_JOIN`) so the level starts again with the next run.
- **Room controls.** `SESSION_REFUSE` bits 11 and 12 mean the room is closed to new players and the room is full.
  `SESSION_REJOIN` is still accepted in a closed room. `SESSION_REMOVE` (0x001D) has one byte, reason 0 (removed by
  the host); the client ends with `COOP_SESSION_END_REMOVED`.
- **Target callout.** `CALLOUT` (0x0083) has u8 sender player and u8 actor index in `gActors` (0 to 59). The host relays
  it; each client marks that target for 8 seconds in the sender's chat color and shows `Target called!`.
- **Split-screen pair as one client (item 8).** A local pair joins as one client: `SESSION_HELLO` has flag bit 0 set,
  the host assigns two free seats (or two free wingmen on a late join) and names both in `SESSION_WELCOME`; `FULL` is
  returned when fewer than two seats or wingmen are free. Each seat later gets its own name and picture (see
  Per-seat identity); a client has one ship color, which covers both seats of its pair (changed later: each owned
  seat has its own ship colors and ship model; see Ship colors and ship models). `SESSION_PICK` carries the
  owned slot as its first byte, `SESSION_REJOIN` carries both characters, and both seats are kept or removed together;
  removing one seat removes the whole peer. Lockstep frames carry each seat of the pair at its explicit player number,
  and local input controllers 0 and 1 drive the two local seats. Protocol version 18 added the pair; version 19 adds
  per-seat names and pictures and the room state.
- **Per-seat identity (item 6).** `SESSION_NAME` and `SESSION_AVATAR` now take any slot the peer owns, so the two
  seats of a split-screen pair have separate names and pictures. A client sends each local seat's name and picture
  in turn after the welcome; the host validates each against its owned seats and shares the four-slot list as
  before. `SESSION_SHIP` stays one scheme per client and covers both seats of its pair (changed later: each owned
  seat has its own ship colors and ship model; see Ship colors and ship models). The old single-seat calls
  wrap local seat 0.
- **Ready check and room state (item 9).** `SESSION_READY` (0x001E) carries the client's ready flag (both seats of a
  pair together) to the host, with every byte it does not own set to 0. The host sends the room state to each joined
  client: four ready bytes (the host is always ready), four partner bytes (the other seat of the same split-screen
  pair, or 0xFF), and a flags byte whose bit 0 is the host's ready check. A malformed ready message or a ready flag
  from a seat the peer does not own ends the session. On a client, a room state that cannot be read, one where the
  host is not ready, or one whose partner map is not a matching pair ends the session. The host only sends the room
  state when a ready check, a ready flag or a pair partner needs sharing (and once to clear it), so a plain
  single-client room keeps its old message sequence.
- **Lobby room info (protocol version 25).** `SESSION_ROOM` (0x001F) is the host's room info for the in-game lobby,
  58 bytes: [0] balance (0 original, 1 co-op), [1] shared lives (0 separate, 1 shared), [2] lives (0 default, 1 to 9),
  [3] friendly fire (0 off, 1 half, 2 full), [4] max players (2 to 4), [5] late join (0 or 1), [6] ready check (0 or 1),
  [7] mode index, [8] start level index, [9] countdown (0 none, else seconds left, 1 to 3), [10..33] mode name and
  [34..57] start level name (NUL-padded printable ASCII with a closing NUL). The host sends it to each joined client
  when it changes and to each peer that joins. On a client, a wrong size, an out-of-range value, or an open or
  non-printable name ends the peer's session. Display only: the rules that start a level still travel in the
  level-start values, and nothing here enters the game state or the state hash.
- **Join code (item 5, protocol version 20).** `SESSION_HELLO` is now one flags byte, 8 join-code bytes (upper-case
  letters or digits, zero padded, all zero for an open room), then the identity. Dashes and spaces are ignored and
  lower case becomes upper case. A host with a join code refuses a hello whose code differs with `SESSION_REFUSE` bit
  13 (`JOIN_CODE`, text "This room needs a join code."); an open host accepts any valid code. A code with a gap, a
  lower-case letter, another character or a code longer than 8 bytes makes the hello malformed. `SESSION_REJOIN` is
  unchanged and carries no code.
- **Live spectator (item 1).** `SESSION_HELLO` flag bit 1 asks to watch with no player seat or wingman. The host
  accepts a spectator after the level started, sends `SESSION_WELCOME` with seat bytes 0 and 0, and sends it the save,
  level starts, roster, names, pictures, ships, room state and all lockstep inputs. In lockstep the host sets the
  spectator peer's `peerMask` to every present player; the spectator has local mask 0, sends only confirmations with
  no input blocks, and runs no desync check or repair. Both flag bits 0 and 1 together are malformed. A spectator
  leaving clears no seat and starts no recovery.
