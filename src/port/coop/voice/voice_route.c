#include "voice_route.h"

#include <string.h>

static bool RoutePeerOwnsSeat(const CoopVoiceRouteView* view, int peer, int slot) {
    int count;
    int k;

    if ((view == NULL) || (slot < 0) || (slot >= COOP_VOICE_PLAYERS) || (peer < 0) ||
        (peer >= COOP_NET_MAX_PEERS) || (peer >= view->peerCount)) {
        return false;
    }
    count = view->peerSeatCount[peer];
    for (k = 0; k < count; k++) {
        if (view->peerSeat[peer][k] == slot) {
            return true;
        }
    }
    return false;
}

int CoopVoice_RouteTeamOutgoing(const CoopVoiceRouteView* view, int* peers, int maxPeers) {
    int count = 0;
    int limit;
    int i;

    if ((view == NULL) || (peers == NULL) || (maxPeers <= 0) || (view->self < 0)) {
        return 0;
    }
    if (view->self == 0) {
        limit = (view->peerCount < COOP_NET_MAX_PEERS) ? view->peerCount : COOP_NET_MAX_PEERS;
        for (i = 0; (i < limit) && (count < maxPeers); i++) {
            peers[count++] = i;
        }
    } else if (view->peerCount > 0) {
        peers[count++] = 0; // the host
    }
    return count;
}

bool CoopVoice_RouteTeamIncoming(const CoopVoiceRouteView* view, int fromPeer, uint8_t sender, int* forwardPeers,
                                 int maxPeers, int* forwardCount) {
    int count = 0;
    int i;

    if (forwardCount != NULL) {
        *forwardCount = 0;
    }
    if ((view == NULL) || (view->self < 0) || (sender >= COOP_VOICE_PLAYERS)) {
        return false;
    }
    if (view->self == 0) {
        // On the host a client's voice must carry one of that client's own player slots.
        if (!RoutePeerOwnsSeat(view, fromPeer, (int) sender)) {
            return false;
        }
        if (forwardPeers != NULL) {
            for (i = 0; (i < view->peerCount) && (i < COOP_NET_MAX_PEERS); i++) {
                if ((i != fromPeer) && (count < maxPeers)) {
                    forwardPeers[count++] = i;
                }
            }
        }
        if (forwardCount != NULL) {
            *forwardCount = count;
        }
        return true;
    }
    // A client accepts team voice only from the host (peer 0) and never as one of its own seats.
    return (fromPeer == 0) && ((view->ownMask & (1u << sender)) == 0);
}

int CoopVoice_RoutePrivateIncoming(const CoopVoiceRouteView* view, int fromPeer, uint8_t sender, uint8_t target) {
    if ((view == NULL) || (view->self < 0) || (sender >= COOP_VOICE_PLAYERS) ||
        (target >= COOP_VOICE_PLAYERS) || (sender == target)) {
        return COOP_VOICE_ROUTE_DROP;
    }
    if (view->self == 0) {
        bool owns = RoutePeerOwnsSeat(view, fromPeer, (int) sender);

        return CoopVoice_PrivateRelayPeer(false, fromPeer, owns, (int) target, view->playerPeer[target],
                                          view->peerCount);
    }
    if ((fromPeer != 0) || ((view->ownMask & (1u << sender)) != 0) || ((view->ownMask & (1u << target)) == 0)) {
        return COOP_VOICE_ROUTE_DROP;
    }
    return COOP_VOICE_ROUTE_LOCAL;
}

int CoopVoice_RoutePrivateOutgoing(const CoopVoiceRouteView* view, uint8_t target) {
    if ((view == NULL) || (view->self < 0) || (target >= COOP_VOICE_PLAYERS) ||
        ((view->ownMask & (1u << target)) != 0)) {
        return COOP_VOICE_ROUTE_DROP;
    }
    if (view->self == 0) {
        return CoopVoice_PrivateRelayPeer(true, 0, true, (int) target, view->playerPeer[target], view->peerCount);
    }
    return (view->peerCount > 0) ? 0 : COOP_VOICE_ROUTE_DROP;
}

void CoopVoice_SeqInit(CoopVoiceSequence* seq) {
    if (seq == NULL) {
        return;
    }
    memset(seq, 0, sizeof(*seq));
}

void CoopVoice_SeqOpen(CoopVoiceSequence* seq) {
    if (seq != NULL) {
        seq->open = true;
    }
}

void CoopVoice_SeqClose(CoopVoiceSequence* seq) {
    if (seq != NULL) {
        // Keep teamSeq and privateSeq: sequence numbers continue across a voice close and reopen.
        seq->open = false;
    }
}

bool CoopVoice_SeqNextTeam(CoopVoiceSequence* seq, uint8_t* out) {
    if ((seq == NULL) || (out == NULL) || !seq->open) {
        return false;
    }
    *out = seq->teamSeq++;
    return true;
}

bool CoopVoice_SeqNextPrivate(CoopVoiceSequence* seq, uint8_t* out) {
    if ((seq == NULL) || (out == NULL) || !seq->open) {
        return false;
    }
    *out = seq->privateSeq++;
    return true;
}
