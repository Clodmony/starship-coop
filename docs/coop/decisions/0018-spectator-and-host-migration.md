# 0018: Live spectators as seatless peers; host migration by relay re-host

- Date: 2026-12-19
- Status: Accepted (owner follow-up items 1 and 2)

## Context

Follow-up item 1 asks for a live spectator mode. Follow-up item 2 asks for host migration.

The co-op transport is a star: every client has one reliable connection to the host, and the relay server forwards
every datagram between one host socket and each client socket. A client cannot become the host of an existing session
without a new connection, new session id, and the host's simulation state. A transparent transfer of the host role is
therefore not possible with the current transport and relay model.

## Decision

1. **Spectator (item 1).** A spectator is a session peer with no player seat. It sends `SESSION_HELLO` with flags bit 1,
   receives welcome `0, 0`, consumes no seat or wingman, and may join after the level started. The host sends it the same
   save, level start, roster, names, pictures, ships, room state and lockstep inputs as a player. In lockstep the
   spectator has local mask 0, sends only confirmations, and runs no desync check or repair. Leaving as a spectator
   clears no seat and starts no recovery. A spectator does not rejoin after a lost connection.
2. **Host migration (item 2).** Migration is an explicit relay re-host. The menu remembers the last relay server and
   room (`lastRelayServer`, `lastRelayRoom`) and, while idle, offers `Host room XXXX-XXXX again`
   (`CoopMenu_TakeOverHost`). This calls the normal relay host path on the same server and room. The old session is not
   carried over: the remaining players join the new room again and the new host starts the level from its own save.
   Direct UDP, Steam and Open Net sessions have no automatic takeover.

## Consequences

- No protocol change is needed for host migration beyond the existing relay room create/join control packets.
- A takeover succeeds once the relay room is free (the old host released it, or its room entry expired).
- Spectator mode adds one HELLO flag bit and one refusal-independent path; it does not change the simulation or the
  state hash.
