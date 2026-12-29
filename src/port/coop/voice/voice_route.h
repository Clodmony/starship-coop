#pragma once

// Voice routing and sequence numbers, the pure part used by voice.c. No SDL and no session or game headers, so tests
// can drive the same functions with a fake session view and a fake transport. Voice is display only: nothing here
// touches the game state, the state hash or lockstep.

#include <stdbool.h>
#include <stdint.h>

#include "port/coop/net/transport.h"
#include "voice_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

// The parts of a session that voice routing needs. self is the local player slot (0 on a host, the first owned seat
// on a client, -1 when none); ownMask holds every local seat (bit 0 = P1). peerCount is the number of transport peers
// (COOP_NET_MAX_PEERS on a host, 1 on a client). Host only: peerSeatCount/peerSeat name each transport peer's owned
// seats (peer 0 is the first client) and playerPeer[slot] is the host peer that owns slot, or -1 for the host's own
// slot or a free slot.
typedef struct {
    int self;
    uint32_t ownMask;
    int peerCount;
    int peerSeatCount[COOP_NET_MAX_PEERS];
    int peerSeat[COOP_NET_MAX_PEERS][2];
    int playerPeer[COOP_VOICE_PLAYERS];
} CoopVoiceRouteView;

// Team outgoing destinations: a host sends to every peer, a client to the host (peer 0). Returns the count written.
int CoopVoice_RouteTeamOutgoing(const CoopVoiceRouteView* view, int* peers, int maxPeers);
// Checks one received team packet. False when the sender does not own its slot (host) or the packet is not from the
// host or names one of this game's own seats (client). On a host, forwardPeers receives the other peers to relay the
// packet to; on a client no relay is needed (count 0).
bool CoopVoice_RouteTeamIncoming(const CoopVoiceRouteView* view, int fromPeer, uint8_t sender, int* forwardPeers,
                                 int maxPeers, int* forwardCount);
// Routes one received private packet: COOP_VOICE_ROUTE_LOCAL to play it here, a peer index to forward it to that
// peer only, or COOP_VOICE_ROUTE_DROP. Host validates the sender's seat and target; a client accepts only from the
// host, as another player, and only to one of its own seats.
int CoopVoice_RoutePrivateIncoming(const CoopVoiceRouteView* view, int fromPeer, uint8_t sender, uint8_t target);
// Destination for one private packet this game sends: the target's client peer (host) or the host (client), or
// COOP_VOICE_ROUTE_DROP for an own seat, a free target or a bad slot.
int CoopVoice_RoutePrivateOutgoing(const CoopVoiceRouteView* view, uint8_t target);

// Packet sequence numbers, separate for team and private voice. Closing and reopening the audio devices keeps both
// counters running, like sSendSeq did before; only CoopVoice_SeqInit resets them.
typedef struct {
    uint8_t teamSeq;
    uint8_t privateSeq;
    bool open;
} CoopVoiceSequence;

void CoopVoice_SeqInit(CoopVoiceSequence* seq);
void CoopVoice_SeqOpen(CoopVoiceSequence* seq);
void CoopVoice_SeqClose(CoopVoiceSequence* seq);
// Takes the next sequence number and increments it. False while closed or for NULL.
bool CoopVoice_SeqNextTeam(CoopVoiceSequence* seq, uint8_t* out);
bool CoopVoice_SeqNextPrivate(CoopVoiceSequence* seq, uint8_t* out);

#ifdef __cplusplus
}
#endif
