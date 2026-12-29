// Tests the pure part of proximity voice chat without SDL or a game: the VOICE and VOICE_PRIVATE packet layouts,
// IMA ADPCM compression, the silence gate, beep, the private radio target, relay, routing with a fake session and
// transport, packet sequence continuity, key-state rules, the distance gain, the jitter buffer (voice_protocol.c,
// voice_route.c) and the in-game comms voice filter (voice_filter.c). tools/coop/voice_test.py compiles and runs this
// file.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "port/coop/voice/voice_filter.h"
#include "port/coop/voice/voice_protocol.h"
#include "port/coop/voice/voice_route.h"

static int sChecks = 0;
static int sFailed = 0;

static void Check(int ok, const char* what) {
    sChecks++;
    if (!ok) {
        sFailed++;
        printf("FAIL %s\n", what);
    }
}

static void Fill(int16_t* samples, int count, int value) {
    int i;

    for (i = 0; i < count; i++) {
        samples[i] = (int16_t) value;
    }
}

static int All(const int16_t* samples, int count, int value) {
    int i;

    for (i = 0; i < count; i++) {
        if (samples[i] != value) {
            return 0;
        }
    }
    return 1;
}

static void FillSine(int16_t* samples, int count, float hz, float amp) {
    int i;

    for (i = 0; i < count; i++) {
        samples[i] = (int16_t) lrintf(amp * sinf(2.0f * 3.14159265358979323846f * hz * (float) i /
                                             (float) COOP_VOICE_RATE));
    }
}

static float FrameError(const int16_t* a, const int16_t* b, int count) {
    double sum = 0.0;
    int i;

    for (i = 0; i < count; i++) {
        double d = (double) a[i] - (double) b[i];

        sum += d * d;
    }
    return (float) sqrt(sum / (double) count);
}

static void TestPackets(void) {
    int16_t in[COOP_VOICE_FRAME_SAMPLES];
    int16_t out[COOP_VOICE_FRAME_SAMPLES];
    uint8_t packet[COOP_VOICE_PACKET_BYTES + 4];
    uint8_t sender = 99;
    uint8_t seq = 99;
    int i;

    Check((COOP_VOICE_ADPCM_BYTES == 164) && (COOP_VOICE_PACKET_BYTES == 167) &&
              (COOP_VOICE_PRIVATE_PACKET_BYTES == 168),
          "compressed packet sizes");
    FillSine(in, COOP_VOICE_FRAME_SAMPLES, 440.0f, 12000.0f);
    memset(packet, 0xA5, sizeof(packet));
    Check(CoopVoice_PacketWrite(packet, 2, 250, in) == COOP_VOICE_PACKET_BYTES, "packet write size");
    Check((packet[0] == 2) && (packet[1] == 250) && (packet[2] == 0), "packet header");
    Check(packet[COOP_VOICE_HEADER + 3] == 0, "packet codec reserved byte is zero");
    Check(packet[COOP_VOICE_HEADER + 2] <= 88, "packet codec step index in range");
    memset(out, 0, sizeof(out));
    Check(CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES, &sender, &seq, out), "packet read");
    Check((sender == 2) && (seq == 250), "packet read header");
    Check(FrameError(in, out, COOP_VOICE_FRAME_SAMPLES) < 900.0f, "packet ADPCM round trip stays close");
    Check(CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES, NULL, NULL, out), "packet read NULL headers");

    // Extreme samples still encode and decode in range.
    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        in[i] = (i & 1) ? 32767 : -32768;
    }
    Check(CoopVoice_PacketWrite(packet, 0, 0, in) == COOP_VOICE_PACKET_BYTES, "packet write extremes");
    Check(CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES, &sender, &seq, out), "packet read extremes");
    Check((out[0] == -32768) && (out[1] > -32768), "packet extremes decode in range");

    Check(CoopVoice_PacketWrite(packet, 4, 0, in) == 0, "packet write rejects sender 4");
    Check(CoopVoice_PacketWrite(packet, 0, 0, NULL) == 0, "packet write rejects NULL samples");
    Check(CoopVoice_PacketWrite(NULL, 0, 0, in) == 0, "packet write rejects NULL output");
    Check(!CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES - 1, &sender, &seq, out), "packet read wrong size");
    Check(!CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES + 1, &sender, &seq, out), "packet read wrong size +1");
    packet[0] = 4;
    Check(!CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES, &sender, &seq, out), "packet read sender 4");
    packet[0] = 1;
    packet[2] = 1;
    Check(!CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES, &sender, &seq, out), "packet read reserved nonzero");
    packet[2] = 0;
    packet[COOP_VOICE_HEADER + 2] = 89;
    Check(!CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES, &sender, &seq, out),
          "packet read rejects bad step index");
    packet[COOP_VOICE_HEADER + 2] = 0;
    packet[COOP_VOICE_HEADER + 3] = 1;
    Check(!CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES, &sender, &seq, out),
          "packet read rejects bad codec reserved");
    packet[COOP_VOICE_HEADER + 3] = 0;
    Check(!CoopVoice_PacketRead(NULL, COOP_VOICE_PACKET_BYTES, &sender, &seq, out), "packet read NULL data");
    Check(!CoopVoice_PacketRead(packet, COOP_VOICE_PACKET_BYTES, &sender, &seq, NULL), "packet read NULL samples");
}

static void TestPrivatePackets(void) {
    int16_t in[COOP_VOICE_FRAME_SAMPLES];
    int16_t out[COOP_VOICE_FRAME_SAMPLES];
    uint8_t packet[COOP_VOICE_PRIVATE_PACKET_BYTES + 4];
    uint8_t team[COOP_VOICE_PACKET_BYTES + 4];
    uint8_t sender = 99;
    uint8_t target = 99;
    uint8_t seq = 99;

    FillSine(in, COOP_VOICE_FRAME_SAMPLES, 440.0f, 12000.0f);
    memset(packet, 0xA5, sizeof(packet));
    Check(CoopVoice_PrivatePacketWrite(packet, 2, 3, 200, in) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "private packet write size");
    Check((packet[0] == 3) && (packet[1] == 2) && (packet[2] == 200) && (packet[3] == 0), "private packet header");
    Check(packet[COOP_VOICE_PRIVATE_HEADER + 3] == 0, "private codec reserved byte is zero");
    memset(out, 0, sizeof(out));
    Check(CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES, &sender, &target, &seq, out),
          "private packet read");
    Check((sender == 2) && (target == 3) && (seq == 200), "private packet read header");
    Check(FrameError(in, out, COOP_VOICE_FRAME_SAMPLES) < 900.0f, "private packet ADPCM round trip stays close");
    Check(CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES, NULL, NULL, NULL, out),
          "private packet read NULL headers");

    Check(CoopVoice_PrivatePacketWrite(packet, 4, 1, 0, in) == 0, "private packet write rejects sender 4");
    Check(CoopVoice_PrivatePacketWrite(packet, 1, 4, 0, in) == 0, "private packet write rejects target 4");
    Check(CoopVoice_PrivatePacketWrite(packet, 2, 2, 0, in) == 0, "private packet write rejects self target");
    Check(CoopVoice_PrivatePacketWrite(packet, 1, 2, 0, NULL) == 0, "private packet write rejects NULL samples");
    Check(CoopVoice_PrivatePacketWrite(NULL, 1, 2, 0, in) == 0, "private packet write rejects NULL output");
    Check(!CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES - 1, &sender, &target, &seq, out),
          "private packet read wrong size -1");
    Check(!CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES + 1, &sender, &target, &seq, out),
          "private packet read wrong size +1");
    packet[0] = 4;
    Check(!CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES, &sender, &target, &seq, out),
          "private packet read target 4");
    packet[0] = 3;
    packet[1] = 4;
    Check(!CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES, &sender, &target, &seq, out),
          "private packet read sender 4");
    packet[0] = 2;
    packet[1] = 2;
    Check(!CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES, &sender, &target, &seq, out),
          "private packet read self target");
    packet[0] = 3;
    packet[1] = 2;
    packet[3] = 1;
    Check(!CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES, &sender, &target, &seq, out),
          "private packet read reserved nonzero");
    packet[3] = 0;
    packet[COOP_VOICE_PRIVATE_HEADER + 2] = 89;
    Check(!CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES, &sender, &target, &seq, out),
          "private packet read rejects bad step index");
    packet[COOP_VOICE_PRIVATE_HEADER + 2] = 0;
    Check(!CoopVoice_PrivatePacketRead(NULL, COOP_VOICE_PRIVATE_PACKET_BYTES, &sender, &target, &seq, out),
          "private packet read NULL data");
    Check(!CoopVoice_PrivatePacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES, &sender, &target, &seq, NULL),
          "private packet read NULL samples");

    // The two layouts have different sizes, so neither parser accepts the other packet.
    memset(team, 0, sizeof(team));
    Check(CoopVoice_PacketWrite(team, 2, 7, in) == COOP_VOICE_PACKET_BYTES, "team packet write for cross-check");
    Check(!CoopVoice_PacketRead(packet, COOP_VOICE_PRIVATE_PACKET_BYTES, &sender, &seq, out),
          "team parser rejects private packet");
    Check(!CoopVoice_PrivatePacketRead(team, COOP_VOICE_PACKET_BYTES, &sender, &target, &seq, out),
          "private parser rejects team packet");
}

static void TestCompressionGateBeep(void) {
    int16_t in[COOP_VOICE_FRAME_SAMPLES];
    int16_t out[COOP_VOICE_FRAME_SAMPLES];
    int16_t second[COOP_VOICE_FRAME_SAMPLES];
    uint8_t codec[COOP_VOICE_ADPCM_BYTES];
    int16_t beep[800];
    int i;
    int peak = 0;

    // Silence compresses to silence.
    Fill(in, COOP_VOICE_FRAME_SAMPLES, 0);
    CoopVoice_CompressFrame(in, codec);
    Check(CoopVoice_DecompressFrame(codec, out), "decompress silence");
    Check(All(out, COOP_VOICE_FRAME_SAMPLES, 0), "silence stays silence through ADPCM");
    Check((codec[3] == 0) && (codec[2] <= 88), "ADPCM header fields");

    // A sine round trip is close and each frame decodes on its own.
    FillSine(in, COOP_VOICE_FRAME_SAMPLES, 1000.0f, 9000.0f);
    CoopVoice_CompressFrame(in, codec);
    Check(CoopVoice_DecompressFrame(codec, out), "decompress sine");
    Check(FrameError(in, out, COOP_VOICE_FRAME_SAMPLES) < 700.0f, "ADPCM sine error is small");
    // A loud frame must not overflow the index search and must stay close to the input.
    FillSine(in, COOP_VOICE_FRAME_SAMPLES, 1000.0f, 30000.0f);
    CoopVoice_CompressFrame(in, codec);
    Check(CoopVoice_DecompressFrame(codec, out), "decompress loud sine");
    Check(FrameError(in, out, COOP_VOICE_FRAME_SAMPLES) < 2500.0f, "ADPCM loud sine error is small");
    Check(codec[2] <= 88, "ADPCM loud sine step index in range");
    // A full-scale square wave is finite and in range.
    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        in[i] = (i & 1) ? 32767 : -32768;
    }
    CoopVoice_CompressFrame(in, codec);
    Check(CoopVoice_DecompressFrame(codec, out), "decompress full-scale wave");
    Check((codec[2] <= 88) && (codec[3] == 0), "full-scale wave codec header");
    Check(out[0] == -32768, "full-scale wave keeps first sample");
    FillSine(second, COOP_VOICE_FRAME_SAMPLES, 300.0f, 3000.0f);
    CoopVoice_CompressFrame(second, codec);
    Check(CoopVoice_DecompressFrame(codec, second), "decompress second frame");
    Check(FrameError(in, second, COOP_VOICE_FRAME_SAMPLES) > 700.0f, "frames are independent");

    CoopVoice_CompressFrame(NULL, codec);
    CoopVoice_CompressFrame(in, NULL);
    Check(!CoopVoice_DecompressFrame(NULL, out), "decompress NULL codec");
    Check(!CoopVoice_DecompressFrame(codec, NULL), "decompress NULL samples");
    codec[3] = 1;
    Check(!CoopVoice_DecompressFrame(codec, out), "decompress rejects reserved");
    codec[3] = 0;
    codec[2] = 89;
    Check(!CoopVoice_DecompressFrame(codec, out), "decompress rejects step index");

    // Silence gate: off at -80 always opens; -50 dB is a peak of about 104.
    Fill(in, COOP_VOICE_FRAME_SAMPLES, 0);
    in[10] = 103;
    Check(CoopVoice_GateOpen(in, COOP_VOICE_FRAME_SAMPLES, -50) == false, "gate closes below -50 dB");
    in[10] = 104;
    Check(CoopVoice_GateOpen(in, COOP_VOICE_FRAME_SAMPLES, -50), "gate opens at -50 dB");
    Fill(in, COOP_VOICE_FRAME_SAMPLES, 0);
    Check(CoopVoice_GateOpen(in, COOP_VOICE_FRAME_SAMPLES, -80), "gate off lets silence through");
    Check(!CoopVoice_GateOpen(in, COOP_VOICE_FRAME_SAMPLES, -60), "gate -60 closes on silence");
    Check(!CoopVoice_GateOpen(NULL, COOP_VOICE_FRAME_SAMPLES, -80), "gate NULL is closed");
    Check(!CoopVoice_GateOpen(in, 0, -80), "gate empty is closed");
    in[0] = -32768;
    Check(CoopVoice_GateOpen(in, COOP_VOICE_FRAME_SAMPLES, 0), "gate 0 dB opens on full scale");

    // Beep: faded ends, bounded peak, safe for NULL and bad values.
    CoopVoice_BeepWrite(beep, 800, 1200, 50);
    Check((beep[0] == 0) && (beep[799] == 0), "beep fades at the ends");
    for (i = 0; i < 800; i++) {
        int v = beep[i] < 0 ? -beep[i] : beep[i];

        if (v > peak) {
            peak = v;
        }
    }
    Check((peak > 15000) && (peak <= 16384), "beep peak follows volume");
    CoopVoice_BeepWrite(NULL, 800, 1200, 50);
    CoopVoice_BeepWrite(beep, 0, 1200, 50);
    CoopVoice_BeepWrite(beep, 800, 1200, 0);
    Check(All(beep, 800, 0), "beep zero volume is silence");
}

static void TestPrivateTargets(void) {
    Check(CoopVoice_NextRadioTarget(-1, 0x0Fu, 0x01u) == 1, "target first other player");
    Check(CoopVoice_NextRadioTarget(1, 0x0Fu, 0x01u) == 2, "target cycle to P3");
    Check(CoopVoice_NextRadioTarget(2, 0x0Fu, 0x01u) == 3, "target cycle to P4");
    Check(CoopVoice_NextRadioTarget(3, 0x0Fu, 0x01u) == -1, "target cycle ends at OFF");
    Check(CoopVoice_NextRadioTarget(-1, 0x0Fu, 0x00u) == 0, "target cycle includes P1 when not own");
    Check(CoopVoice_NextRadioTarget(0, 0x0Fu, 0x00u) == 1, "target cycle unowned P1 to P2");
    Check(CoopVoice_NextRadioTarget(-1, 0x0Bu, 0x01u) == 1, "target skips own P1 and empty slot");
    Check(CoopVoice_NextRadioTarget(1, 0x0Bu, 0x01u) == 3, "target skips empty slot to P4");
    Check(CoopVoice_NextRadioTarget(3, 0x0Bu, 0x01u) == -1, "target ends after P4");
    Check(CoopVoice_NextRadioTarget(-1, 0x0Bu, 0x03u) == 3, "target skips own seats and empty slots");
    Check(CoopVoice_NextRadioTarget(3, 0x0Bu, 0x03u) == -1, "target single remaining slot ends at OFF");
    Check(CoopVoice_NextRadioTarget(-1, 0x03u, 0x01u) == 1, "target only other player");
    Check(CoopVoice_NextRadioTarget(1, 0x03u, 0x01u) == -1, "target single other player turns OFF");
    Check(CoopVoice_NextRadioTarget(-1, 0x01u, 0x01u) == -1, "target no other players");
    Check(CoopVoice_NextRadioTarget(2, 0x03u, 0x01u) == 1, "invalid current target starts at first other");
    Check(CoopVoice_NextRadioTarget(7, 0x0Fu, 0u) == 0, "out of range current target starts at first");

    // Previous target cycles the other way and ends at OFF after the first candidate.
    Check(CoopVoice_PreviousRadioTarget(-1, 0x0Fu, 0x01u) == 3, "previous target from OFF starts at P4");
    Check(CoopVoice_PreviousRadioTarget(3, 0x0Fu, 0x01u) == 2, "previous target P4 to P3");
    Check(CoopVoice_PreviousRadioTarget(1, 0x0Fu, 0x01u) == -1, "previous target first turns OFF");
    Check(CoopVoice_PreviousRadioTarget(-1, 0x0Fu, 0x00u) == 3, "previous includes unowned P4");
    Check(CoopVoice_PreviousRadioTarget(-1, 0x0Bu, 0x01u) == 3, "previous skips own and empty slots");
    Check(CoopVoice_PreviousRadioTarget(-1, 0x01u, 0x01u) == -1, "previous no other players");
}

static void TestPrivateRoute(void) {
    // Host peers are 0 to 2 (peer 0 is the first client); the host's own slot is 0.
    Check(CoopVoice_PrivateRelayPeer(true, 0, true, 2, 1, COOP_NET_MAX_PEERS) == 1, "route host to client peer 1");
    Check(CoopVoice_PrivateRelayPeer(true, 0, true, 3, 2, COOP_NET_MAX_PEERS) == 2,
          "route host to client peer 2");
    Check(CoopVoice_PrivateRelayPeer(true, 0, true, 1, 0, COOP_NET_MAX_PEERS) == 0,
          "route host to client peer 0");
    Check(CoopVoice_PrivateRelayPeer(true, 0, true, 0, -1, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_DROP,
          "route host cannot target own slot");
    Check(CoopVoice_PrivateRelayPeer(true, 1, true, 2, 1, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_DROP,
          "route host send with nonzero sender peer");
    Check(CoopVoice_PrivateRelayPeer(true, 0, true, 2, -1, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_DROP,
          "route host send to free target");
    // Client to client goes to the target peer only; client peer 0 is valid.
    Check(CoopVoice_PrivateRelayPeer(false, 0, true, 3, 2, COOP_NET_MAX_PEERS) == 2,
          "route client peer 0 to target peer");
    Check(CoopVoice_PrivateRelayPeer(false, 1, true, 3, 2, COOP_NET_MAX_PEERS) == 2, "route client to target peer");
    Check(CoopVoice_PrivateRelayPeer(false, 1, true, 0, -1, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_LOCAL,
          "route client to host plays locally");
    Check(CoopVoice_PrivateRelayPeer(false, 1, false, 3, 2, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_DROP,
          "route forged sender dropped");
    Check(CoopVoice_PrivateRelayPeer(false, 1, true, 2, 1, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_DROP,
          "route own split-screen partner dropped");
    Check(CoopVoice_PrivateRelayPeer(false, 0, true, 3, 2, COOP_NET_MAX_PEERS) == 2,
          "route client packet with peer 0 relayed");
    Check(CoopVoice_PrivateRelayPeer(false, 1, true, 0, 1, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_LOCAL,
          "route host target ignores target peer field");
    Check(CoopVoice_PrivateRelayPeer(false, 1, true, 2, -1, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_DROP,
          "route free target dropped");
    Check(CoopVoice_PrivateRelayPeer(false, 1, true, 2, 3, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_DROP,
          "route target peer out of range");
    Check(CoopVoice_PrivateRelayPeer(false, 1, true, -1, 1, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_DROP,
          "route invalid target -1 dropped");
    Check(CoopVoice_PrivateRelayPeer(false, 1, true, 4, 1, COOP_NET_MAX_PEERS) == COOP_VOICE_ROUTE_DROP,
          "route invalid target 4 dropped");
    Check(CoopVoice_PrivateRelayPeer(false, 1, true, 2, 2, 1) == COOP_VOICE_ROUTE_DROP,
          "route peer count 1 rejects client packet");
    Check(CoopVoice_PrivateRelayPeer(false, 0, true, 2, 1, 1) == COOP_VOICE_ROUTE_DROP,
          "route sender peer out of range dropped");
}

static CoopVoiceRouteView HostView(void) {
    CoopVoiceRouteView v;

    memset(&v, 0, sizeof(v));
    v.self = 0;
    v.ownMask = 0x01u;
    v.peerCount = COOP_NET_MAX_PEERS;
    // Peer 0 owns P2, peer 1 owns P3, peer 2 owns P4.
    v.peerSeatCount[0] = 1;
    v.peerSeat[0][0] = 1;
    v.peerSeatCount[1] = 1;
    v.peerSeat[1][0] = 2;
    v.peerSeatCount[2] = 1;
    v.peerSeat[2][0] = 3;
    v.playerPeer[0] = -1;
    v.playerPeer[1] = 0;
    v.playerPeer[2] = 1;
    v.playerPeer[3] = 2;
    return v;
}

static CoopVoiceRouteView ClientView(int self, uint32_t ownMask) {
    CoopVoiceRouteView v;

    memset(&v, 0, sizeof(v));
    v.self = self;
    v.ownMask = ownMask;
    v.peerCount = 1;
    v.playerPeer[0] = 0;
    v.playerPeer[1] = -1;
    v.playerPeer[2] = -1;
    v.playerPeer[3] = -1;
    return v;
}

// A fake transport node: records messages sent to each peer. The route functions decide where each packet goes,
// like CoopVoice_Message and CoopVoice_PrivateMessage do with a real session.
typedef struct {
    int count[COOP_NET_MAX_PEERS];
    uint16_t lastMsg[COOP_NET_MAX_PEERS];
    uint8_t lastPacket[COOP_NET_MAX_PEERS][COOP_VOICE_PRIVATE_PACKET_BYTES];
    uint16_t lastSize[COOP_NET_MAX_PEERS];
} FakeTransport;

static void FakeSend(FakeTransport* t, int peer, uint16_t msgId, const uint8_t* packet, uint16_t size) {
    if ((t == NULL) || (peer < 0) || (peer >= COOP_NET_MAX_PEERS)) {
        return;
    }
    t->lastMsg[peer] = msgId;
    t->lastSize[peer] = size;
    memcpy(t->lastPacket[peer], packet, size);
    t->count[peer]++;
}

static void TestRouting(void) {
    CoopVoiceRouteView host = HostView();
    CoopVoiceRouteView c1 = ClientView(1, 0x02u);
    CoopVoiceRouteView c2 = ClientView(2, 0x04u);
    CoopVoiceRouteView split = ClientView(1, 0x06u);
    uint8_t teamPacket[COOP_VOICE_PACKET_BYTES];
    uint8_t privatePacket[COOP_VOICE_PRIVATE_PACKET_BYTES];
    int16_t samples[COOP_VOICE_FRAME_SAMPLES];
    int16_t decoded[COOP_VOICE_FRAME_SAMPLES];
    uint8_t sender;
    uint8_t target;
    uint8_t seq;
    int peers[COOP_NET_MAX_PEERS];
    int forwarded[COOP_NET_MAX_PEERS];
    int count;
    int i;
    FakeTransport tx;
    CoopVoiceSequence numbers;
    uint8_t s1;
    uint8_t s2;

    FillSine(samples, COOP_VOICE_FRAME_SAMPLES, 600.0f, 9000.0f);
    Check(CoopVoice_PacketWrite(teamPacket, 1, 7, samples) == COOP_VOICE_PACKET_BYTES, "routing team packet write");
    Check(CoopVoice_PrivatePacketWrite(privatePacket, 1, 2, 9, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "routing private packet write");

    // Team outgoing: host broadcasts to all three client peers; a client sends only to the host.
    count = CoopVoice_RouteTeamOutgoing(&host, peers, COOP_NET_MAX_PEERS);
    Check((count == 3) && (peers[0] == 0) && (peers[1] == 1) && (peers[2] == 2),
          "routing team outgoing host peer order");
    count = CoopVoice_RouteTeamOutgoing(&host, peers, 2);
    Check((count == 2) && (peers[0] == 0) && (peers[1] == 1),
          "routing team outgoing host respects a smaller buffer");
    count = CoopVoice_RouteTeamOutgoing(&c1, peers, COOP_NET_MAX_PEERS);
    Check((count == 1) && (peers[0] == 0), "routing team outgoing client to host");

    // Team incoming: host accepts peer 0's slot 1 and forwards to peers 1 and 2 only (not back to sender).
    Check(CoopVoice_RouteTeamIncoming(&host, 0, 1, forwarded, COOP_NET_MAX_PEERS, &count), "routing team host accepts P2");
    Check((count == 2) && (forwarded[0] == 1) && (forwarded[1] == 2),
          "routing team host forwards to other peers only");
    Check(!CoopVoice_RouteTeamIncoming(&host, 0, 2, forwarded, COOP_NET_MAX_PEERS, &count),
          "routing team host rejects forged slot");
    Check(!CoopVoice_RouteTeamIncoming(&host, 0, 0, forwarded, COOP_NET_MAX_PEERS, &count),
          "routing team host rejects host slot from client");
    Check(!CoopVoice_RouteTeamIncoming(&host, 3, 1, forwarded, COOP_NET_MAX_PEERS, &count),
          "routing team host rejects bad peer");
    Check(CoopVoice_RouteTeamIncoming(&c1, 0, 2, forwarded, COOP_NET_MAX_PEERS, &count),
          "routing team client accepts host P3");
    Check(count == 0, "routing team client does not forward");
    Check(!CoopVoice_RouteTeamIncoming(&c1, 0, 1, forwarded, COOP_NET_MAX_PEERS, &count),
          "routing team client rejects own slot");
    Check(!CoopVoice_RouteTeamIncoming(&c1, 1, 2, forwarded, COOP_NET_MAX_PEERS, &count),
          "routing team client rejects other peer as source");

    // Private host send: target peer only, never the host's own slot or a free slot.
    Check(CoopVoice_RoutePrivateOutgoing(&host, 1) == 0, "routing private host to P2 sends peer 0");
    Check(CoopVoice_RoutePrivateOutgoing(&host, 2) == 1, "routing private host to P3 sends peer 1");
    Check(CoopVoice_RoutePrivateOutgoing(&host, 3) == 2, "routing private host to P4 sends peer 2");
    Check(CoopVoice_RoutePrivateOutgoing(&host, 0) == COOP_VOICE_ROUTE_DROP, "routing private host own slot dropped");
    Check(CoopVoice_RoutePrivateOutgoing(&host, 4) == COOP_VOICE_ROUTE_DROP, "routing private host bad slot dropped");

    // Private client send: always to the host, own seats refused.
    Check(CoopVoice_RoutePrivateOutgoing(&c1, 0) == 0, "routing private client to host");
    Check(CoopVoice_RoutePrivateOutgoing(&c1, 3) == 0, "routing private client to other client via host");
    Check(CoopVoice_RoutePrivateOutgoing(&c1, 1) == COOP_VOICE_ROUTE_DROP, "routing private client own slot dropped");
    Check(CoopVoice_RoutePrivateOutgoing(&split, 2) == COOP_VOICE_ROUTE_DROP,
          "routing private split client partner slot dropped");

    // Private host relay: to target only; host-local target plays here.
    Check(CoopVoice_RoutePrivateIncoming(&host, 0, 1, 0) == COOP_VOICE_ROUTE_LOCAL,
          "routing private to host slot plays locally");
    Check(CoopVoice_RoutePrivateIncoming(&host, 0, 1, 2) == 1, "routing private to peer 1 target only");
    Check(CoopVoice_RoutePrivateIncoming(&host, 0, 1, 3) == 2, "routing private to peer 2 target only");
    Check(CoopVoice_RoutePrivateIncoming(&host, 0, 2, 3) == COOP_VOICE_ROUTE_DROP,
          "routing private host rejects forged sender");
    Check(CoopVoice_RoutePrivateIncoming(&host, 1, 2, 2) == COOP_VOICE_ROUTE_DROP,
          "routing private own split-screen peer target dropped");
    Check(CoopVoice_RoutePrivateIncoming(&host, 2, 3, 1) == 0, "routing private peer 2 to peer 0");
    Check(CoopVoice_RoutePrivateIncoming(&host, 0, 1, 1) == COOP_VOICE_ROUTE_DROP,
          "routing private sender equals target dropped");

    // Private client accept: only from the host, as another player, and only to one of its own seats.
    Check(CoopVoice_RoutePrivateIncoming(&c2, 0, 1, 2) == COOP_VOICE_ROUTE_LOCAL,
          "routing private client accepts host to own slot");
    Check(CoopVoice_RoutePrivateIncoming(&split, 0, 3, 2) == COOP_VOICE_ROUTE_LOCAL,
          "routing private split client accepts to second seat");
    Check(CoopVoice_RoutePrivateIncoming(&c2, 1, 1, 2) == COOP_VOICE_ROUTE_DROP,
          "routing private client rejects non-host peer");
    Check(CoopVoice_RoutePrivateIncoming(&c2, 0, 2, 2) == COOP_VOICE_ROUTE_DROP,
          "routing private client rejects own sender slot");
    Check(CoopVoice_RoutePrivateIncoming(&c2, 0, 1, 3) == COOP_VOICE_ROUTE_DROP,
          "routing private client rejects target of another game");

    // End to end with packet encode/decode and a fake transport: host relays exactly one copy to each target.
    memset(&tx, 0, sizeof(tx));
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        int route = CoopVoice_RoutePrivateIncoming(&host, 0, 1, (uint8_t) (i + 1));

        if (route >= 0) {
            FakeSend(&tx, route, 0x0084, privatePacket, COOP_VOICE_PRIVATE_PACKET_BYTES);
        }
    }
    Check((tx.count[0] == 0) && (tx.count[1] == 1) && (tx.count[2] == 1),
          "routing fake transport one copy to target peer only");
    Check(tx.lastMsg[1] == 0x0084, "routing fake transport private message id");
    Check(CoopVoice_PrivatePacketRead(tx.lastPacket[1], tx.lastSize[1], &sender, &target, &seq, decoded),
          "routing fake transport packet decodes");
    Check((sender == 1) && (target == 2) && (seq == 9), "routing fake transport private header");
    Check(FrameError(samples, decoded, COOP_VOICE_FRAME_SAMPLES) < 700.0f, "routing fake transport decoded voice");

    // Team broadcast through the fake transport: host sends team packets to all three clients.
    memset(&tx, 0, sizeof(tx));
    count = CoopVoice_RouteTeamOutgoing(&host, peers, COOP_NET_MAX_PEERS);
    for (i = 0; i < count; i++) {
        FakeSend(&tx, peers[i], 0x0081, teamPacket, COOP_VOICE_PACKET_BYTES);
    }
    Check((tx.count[0] == 1) && (tx.count[1] == 1) && (tx.count[2] == 1),
          "routing fake transport team broadcast reaches every client");

    // Sequence continuity across close and reopen, separate for team and private.
    CoopVoice_SeqInit(&numbers);
    Check(!CoopVoice_SeqNextTeam(&numbers, &s1) && !CoopVoice_SeqNextPrivate(&numbers, &s2),
          "sequence closed does not hand out numbers");
    CoopVoice_SeqOpen(&numbers);
    Check(CoopVoice_SeqNextTeam(&numbers, &s1) && (s1 == 0), "sequence team starts at 0");
    Check(CoopVoice_SeqNextPrivate(&numbers, &s2) && (s2 == 0), "sequence private starts at 0");
    Check(CoopVoice_SeqNextPrivate(&numbers, &s2) && (s2 == 1), "sequence private increments separately");
    CoopVoice_SeqClose(&numbers);
    CoopVoice_SeqOpen(&numbers);
    Check(CoopVoice_SeqNextPrivate(&numbers, &s2) && (s2 == 2), "sequence private continues after reopen");
    Check(CoopVoice_SeqNextTeam(&numbers, &s1) && (s1 == 1), "sequence team continues after reopen");
    Check(!CoopVoice_SeqNextTeam(NULL, &s1) && !CoopVoice_SeqNextPrivate(&numbers, NULL),
          "sequence NULL safety");
    CoopVoice_SeqOpen(NULL);
    CoopVoice_SeqClose(NULL);
    CoopVoice_SeqInit(NULL);
}

static void TestPrivateKeys(void) {
    CoopVoiceRadioKeys k;
    CoopVoiceRadioInput in;

    CoopVoice_RadioKeysInit(&k);
    Check((k.target == -1) && (k.noticeTarget == -2) && !k.prevTargetDown && !k.prevTalkDown && !k.talkHeld,
          "radio keys init");
    Check((k.prevDirectTarget == -1) && !k.prevPadLeft && !k.prevPadRight && !k.prevPadDown,
          "radio keys init extra fields");
    Check(CoopVoice_RadioKeysNotice(&k, 0) == -2, "radio keys no initial notice");
    CoopVoice_RadioKeysInit(NULL);
    CoopVoice_RadioKeysUpdate(NULL, true, false, true, true, 0x0Fu, 0x01u, 0);
    Check(CoopVoice_RadioKeysNotice(NULL, 0) == -2, "radio keys NULL safety");

    // Target changes on the rising edge only. Selecting shows a 2 s notice.
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x0Fu, 0x01u, 1000);
    Check((k.target == 1) && (k.noticeTarget == 1), "radio target first press");
    Check(CoopVoice_RadioKeysNotice(&k, 1000) == 1, "radio notice at selection");
    Check(CoopVoice_RadioKeysNotice(&k, 2999) == 1, "radio notice just before expiry");
    Check(CoopVoice_RadioKeysNotice(&k, 3000) == -2, "radio notice expires after 2 s");
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x0Fu, 0x01u, 3010);
    Check(k.target == 1, "radio target held does not repeat");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, false, 0x0Fu, 0x01u, 3020);
    Check(k.target == 1, "radio target release keeps target");
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x0Fu, 0x01u, 3030);
    Check((k.target == 2) && (k.noticeTarget == 2), "radio target second press");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, false, 0x0Fu, 0x01u, 3040);

    // Blocked target key has no effect; one held across the block does not fire after it.
    CoopVoice_RadioKeysUpdate(&k, true, true, true, false, 0x0Fu, 0x01u, 3050);
    Check(k.target == 2, "radio target ignored while blocked");
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x0Fu, 0x01u, 3060);
    Check(k.target == 2, "radio target held across block ignored");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, false, 0x0Fu, 0x01u, 3070);
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x0Fu, 0x01u, 3080);
    Check(k.target == 3, "radio target fresh press after block");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, false, 0x0Fu, 0x01u, 3090);
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x0Fu, 0x01u, 3100);
    Check((k.target == -1) && (k.noticeTarget == -1), "radio target cycles to OFF");
    Check(CoopVoice_RadioKeysNotice(&k, 3100) == -1, "radio OFF notice shown");

    // Level gate: a target held while out of a level does not fire when the level starts.
    CoopVoice_RadioKeysInit(&k);
    CoopVoice_RadioKeysUpdate(&k, false, false, true, false, 0x0Fu, 0x01u, 0);
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x0Fu, 0x01u, 20);
    Check(k.target == -1, "radio target held across level start ignored");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, false, 0x0Fu, 0x01u, 40);
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x0Fu, 0x01u, 60);
    Check(k.target == 1, "radio target works after level start");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, false, 0x0Fu, 0x01u, 80);

    // Talk hold: starts on a fresh press, continues while held, stops on release, and requires a fresh press after a
    // block or while the target is OFF.
    CoopVoice_RadioKeysUpdate(&k, true, false, false, true, 0x0Fu, 0x01u, 100);
    Check(k.talkHeld, "radio talk starts on press");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, true, 0x0Fu, 0x01u, 120);
    Check(k.talkHeld, "radio talk continues while held");
    CoopVoice_RadioKeysUpdate(&k, true, true, false, true, 0x0Fu, 0x01u, 140);
    Check(!k.talkHeld, "radio talk stops when blocked");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, true, 0x0Fu, 0x01u, 160);
    Check(!k.talkHeld, "radio talk held across block does not resume");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, false, 0x0Fu, 0x01u, 180);
    Check(!k.talkHeld, "radio talk release keeps talk off");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, true, 0x0Fu, 0x01u, 200);
    Check(k.talkHeld, "radio talk starts again after release");
    CoopVoice_RadioKeysUpdate(&k, false, false, false, true, 0x0Fu, 0x01u, 220);
    Check(!k.talkHeld, "radio talk stops out of level");

    // Talk key held from before a block or before a target is selected does not start until released and pressed.
    CoopVoice_RadioKeysInit(&k);
    CoopVoice_RadioKeysUpdate(&k, true, true, false, true, 0x0Fu, 0x01u, 0);
    Check(!k.talkHeld, "radio talk ignored while blocked from start");
    CoopVoice_RadioKeysUpdate(&k, true, true, true, true, 0x0Fu, 0x01u, 20);
    Check((k.target == -1) && !k.talkHeld, "radio keys both ignored while blocked from start");
    CoopVoice_RadioKeysUpdate(&k, true, false, true, true, 0x0Fu, 0x01u, 40);
    Check((k.target == -1) && !k.talkHeld, "radio keys held across start ignored");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, false, 0x0Fu, 0x01u, 60);
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x0Fu, 0x01u, 80);
    Check((k.target == 1) && !k.talkHeld, "radio target fresh press after start block");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, true, 0x0Fu, 0x01u, 100);
    Check(k.talkHeld, "radio talk fresh press after start block");

    // A target that leaves becomes OFF with a notice; talk stops with it.
    CoopVoice_RadioKeysUpdate(&k, true, false, false, true, 0x01u, 0x01u, 120);
    Check((k.target == -1) && (k.noticeTarget == -1) && !k.talkHeld, "radio target gone resets OFF and stops talk");
    Check(CoopVoice_RadioKeysNotice(&k, 120) == -1, "radio target gone shows OFF notice");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, true, 0x0Fu, 0x01u, 140);
    Check((k.target == -1) && !k.talkHeld, "radio talk held while OFF does not start");

    // A target cycle to OFF on the same tick stops a held talk.
    CoopVoice_RadioKeysInit(&k);
    CoopVoice_RadioKeysUpdate(&k, true, false, true, false, 0x07u, 0x01u, 0);
    Check(k.target == 1, "radio target before cycle to OFF");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, false, 0x07u, 0x01u, 20);
    CoopVoice_RadioKeysUpdate(&k, true, false, false, true, 0x07u, 0x01u, 40);
    Check(k.talkHeld, "radio talk on P2");
    CoopVoice_RadioKeysUpdate(&k, true, false, true, true, 0x07u, 0x01u, 60);
    Check((k.target == 2) && k.talkHeld, "radio target cycle continues talk");
    CoopVoice_RadioKeysUpdate(&k, true, false, false, true, 0x07u, 0x01u, 80);
    CoopVoice_RadioKeysUpdate(&k, true, false, true, true, 0x07u, 0x01u, 100);
    Check((k.target == -1) && !k.talkHeld, "radio target cycle to OFF stops talk");

    // Direct selection: hold the target key and press 1 to 4; only active other slots select, and only once per press.
    CoopVoice_RadioKeysInit(&k);
    in = (CoopVoiceRadioInput) COOP_VOICE_RADIO_INPUT_INIT;
    in.directTarget = 2; // no target key yet: ignored
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 0);
    Check(k.target == -1, "direct target needs the target key");
    in.directTarget = -1;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 10);
    in.targetDown = true;
    in.directTarget = 2;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 20);
    Check((k.target == 2) && (k.noticeTarget == 2), "direct target selects the keyed slot");
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 40);
    Check(k.target == 2, "direct target held stays");
    in.directTarget = 0; // own slot P1: ignored
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 60);
    Check(k.target == 2, "direct target ignores own slot");
    in.directTarget = 2; // fresh press of 3 works again
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 80);
    Check(k.target == 2, "direct target repress selects");
    in.targetDown = false;
    in.directTarget = 3;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 100);
    Check(k.target == 2, "direct target ignored after target key release");

    // Gamepad: L3 + D-pad right/left cycles, down turns OFF, up holds private talk; L3 + D-pad does not talk team.
    CoopVoice_RadioKeysInit(&k);
    in = (CoopVoiceRadioInput) COOP_VOICE_RADIO_INPUT_INIT;
    in.modifierDown = true;
    in.padRight = true;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 200);
    Check(k.target == 1, "pad modifier right selects first target");
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 220);
    Check(k.target == 1, "pad modifier right held does not repeat");
    in.padRight = false;
    in.padLeft = true;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 240);
    Check(k.target == -1, "pad modifier left goes previous to OFF");
    in.padLeft = false;
    in.padRight = true;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 260);
    in.padRight = false;
    in.padUp = true;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 280);
    Check((k.target == 1) && k.talkHeld, "pad modifier up starts private talk");
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 300);
    Check(k.talkHeld, "pad private talk continues while held");
    in.padDown = true;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 320);
    Check((k.target == -1) && !k.talkHeld, "pad modifier down turns target OFF and stops talk");
    in.padDown = false;
    in.padUp = false;
    in.modifierDown = false;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 340);

    // Held across a block: pad talk and target do not resume until released and pressed again.
    CoopVoice_RadioKeysInit(&k);
    in = (CoopVoiceRadioInput) COOP_VOICE_RADIO_INPUT_INIT;
    in.modifierDown = true;
    in.padRight = true;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 400);
    in.padRight = false;
    in.padUp = true;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 420);
    Check(k.talkHeld, "pad talk starts before block");
    CoopVoice_RadioKeysUpdateInput(&k, true, true, &in, 0x0Fu, 0x01u, 440);
    Check(!k.talkHeld, "pad talk stops when blocked");
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 460);
    Check(!k.talkHeld, "pad talk held across block does not resume");
    in.modifierDown = false;
    in.padUp = false;
    CoopVoice_RadioKeysUpdateInput(&k, true, false, &in, 0x0Fu, 0x01u, 480);

    // Pad helper rules.
    Check(CoopVoice_PadTeamPtt(true, false), "pad team ptt on L3 alone");
    Check(!CoopVoice_PadTeamPtt(true, true), "pad team ptt off with D-pad");
    Check(!CoopVoice_PadTeamPtt(false, false), "pad team ptt off without L3");
    Check(CoopVoice_PadPrivateTalk(true, true), "pad private talk on L3 and up");
    Check(!CoopVoice_PadPrivateTalk(true, false), "pad private talk needs up");
    Check(CoopVoice_PadRadioControl(true, true) && !CoopVoice_PadRadioControl(true, false),
          "pad radio control is L3 with D-pad");
}

static void TestGain(void) {
    float prev = 1.0f;
    int i;

    Check(CoopVoice_GainForDistance(0.0f, 200.0f, 800.0f) == 1.0f, "gain at zero");
    Check(CoopVoice_GainForDistance(200.0f, 200.0f, 800.0f) == 1.0f, "gain at near");
    Check(CoopVoice_GainForDistance(500.0f, 200.0f, 800.0f) == 0.5f, "gain half way");
    Check(CoopVoice_GainForDistance(800.0f, 200.0f, 800.0f) == 0.0f, "gain at far");
    Check(CoopVoice_GainForDistance(900.0f, 200.0f, 800.0f) == 0.0f, "gain past far");
    Check(CoopVoice_GainForDistance(300.0f, 200.0f, 200.0f) == 0.0f, "gain far <= near past near");
    Check(CoopVoice_GainForDistance(150.0f, 200.0f, 100.0f) == 1.0f, "gain far <= near inside near");
    for (i = 201; i <= 799; i++) {
        float g = CoopVoice_GainForDistance((float) i, 200.0f, 800.0f);

        Check(g <= prev + 1e-6f && g >= 0.0f && g <= 1.0f, "gain falls smoothly");
        prev = g;
    }
}

static void TestSpeaking(void) {
    int16_t samples[COOP_VOICE_FRAME_SAMPLES];
    int i;

    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        samples[i] = 0;
    }
    Check(CoopVoice_Peak(NULL, COOP_VOICE_FRAME_SAMPLES) == 0, "peak of NULL is zero");
    Check(CoopVoice_Peak(samples, 0) == 0, "peak of no samples is zero");
    Check(CoopVoice_Peak(samples, COOP_VOICE_FRAME_SAMPLES) == 0, "peak of silence is zero");
    Check(!CoopVoice_Loud(samples, COOP_VOICE_FRAME_SAMPLES), "silence is not loud");
    samples[3] = -32768;
    Check(CoopVoice_Peak(samples, COOP_VOICE_FRAME_SAMPLES) == 32768, "peak of -32768 is 32768");
    samples[3] = 32767;
    Check(CoopVoice_Peak(samples, COOP_VOICE_FRAME_SAMPLES) == 32767, "peak of 32767 is 32767");
    samples[3] = 0;
    samples[7] = COOP_VOICE_SPEAK_PEAK - 1;
    Check(!CoopVoice_Loud(samples, COOP_VOICE_FRAME_SAMPLES), "a peak below the threshold is not loud");
    samples[7] = COOP_VOICE_SPEAK_PEAK;
    Check(CoopVoice_Loud(samples, COOP_VOICE_FRAME_SAMPLES), "a peak at the threshold is loud");
    samples[7] = -COOP_VOICE_SPEAK_PEAK;
    Check(CoopVoice_Loud(samples, COOP_VOICE_FRAME_SAMPLES), "a negative peak at the threshold is loud");
    // Item 8: per-player gain from the volume slider and mute.
    Check(CoopVoice_PlayerGain(100, false) == 1.0f, "player gain at 100 is 1");
    Check(CoopVoice_PlayerGain(50, false) == 0.5f, "player gain at 50 is 0.5");
    Check(CoopVoice_PlayerGain(0, false) == 0.0f, "player gain at 0 is 0");
    Check(CoopVoice_PlayerGain(100, true) == 0.0f, "muted player gain is 0");
    Check(CoopVoice_PlayerGain(150, false) == 1.0f, "player gain above 100 is clamped");
    Check(CoopVoice_PlayerGain(-10, false) == 0.0f, "negative player gain is 0");
}

static void TestJitter(void) {
    CoopVoiceJitter j;
    int16_t frame[COOP_VOICE_FRAME_SAMPLES];
    int16_t out[COOP_VOICE_FRAME_SAMPLES];

    CoopVoice_JitterInit(&j);
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 100);
    Check(!CoopVoice_JitterGet(&j, out), "jitter empty get");
    Check(!CoopVoice_JitterPut(NULL, 0, frame), "jitter put NULL");
    Check(!CoopVoice_JitterPut(&j, 0, NULL), "jitter put NULL samples");
    Check(CoopVoice_JitterPut(&j, 0, frame), "jitter put 0");
    Check(!CoopVoice_JitterPut(&j, 0, frame), "jitter duplicate rejected");
    Check(CoopVoice_JitterGet(&j, out) == 1 && All(out, COOP_VOICE_FRAME_SAMPLES, 100), "jitter get 0");
    Check(!CoopVoice_JitterGet(&j, out), "jitter empty after get");

    // A frame that arrives after a newer one is late and dropped; the missing frame is skipped when playing.
    CoopVoice_JitterInit(&j);
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 100);
    Check(CoopVoice_JitterPut(&j, 0, frame), "jitter put seq 0");
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 300);
    Check(CoopVoice_JitterPut(&j, 2, frame), "jitter put seq 2");
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 200);
    Check(!CoopVoice_JitterPut(&j, 1, frame), "jitter drops late seq 1");
    Check(CoopVoice_JitterGet(&j, out) == 1 && All(out, COOP_VOICE_FRAME_SAMPLES, 100), "jitter order 0");
    Check(CoopVoice_JitterGet(&j, out) == 1 && All(out, COOP_VOICE_FRAME_SAMPLES, 300), "jitter skips missing 1");
    Check(!CoopVoice_JitterGet(&j, out), "jitter empty after skip");

    // Frames in order play in order.
    CoopVoice_JitterInit(&j);
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 11);
    Check(CoopVoice_JitterPut(&j, 5, frame), "jitter put seq 5");
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 22);
    Check(CoopVoice_JitterPut(&j, 6, frame), "jitter put seq 6");
    Check(CoopVoice_JitterGet(&j, out) == 1 && All(out, COOP_VOICE_FRAME_SAMPLES, 11), "jitter in order 5");
    Check(CoopVoice_JitterGet(&j, out) == 1 && All(out, COOP_VOICE_FRAME_SAMPLES, 22), "jitter in order 6");
    Check(!CoopVoice_JitterGet(&j, out), "jitter empty after order");

    // Wrap across 255 -> 0.
    CoopVoice_JitterInit(&j);
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 254);
    Check(CoopVoice_JitterPut(&j, 254, frame), "jitter put 254");
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 255);
    Check(CoopVoice_JitterPut(&j, 255, frame), "jitter put 255");
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 0);
    Check(CoopVoice_JitterPut(&j, 0, frame), "jitter put 0 after wrap");
    Check(CoopVoice_JitterGet(&j, out) == 1 && All(out, COOP_VOICE_FRAME_SAMPLES, 254), "jitter wrap 254");
    Check(CoopVoice_JitterGet(&j, out) == 1 && All(out, COOP_VOICE_FRAME_SAMPLES, 255), "jitter wrap 255");
    Check(CoopVoice_JitterGet(&j, out) == 1 && All(out, COOP_VOICE_FRAME_SAMPLES, 0), "jitter wrap 0");
    Check(!CoopVoice_JitterGet(&j, out), "jitter empty after wrap");

    // A long gap starts the buffer over at the new frame.
    CoopVoice_JitterInit(&j);
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 5);
    Check(CoopVoice_JitterPut(&j, 0, frame), "jitter put 0 before gap");
    Fill(frame, COOP_VOICE_FRAME_SAMPLES, 70);
    Check(CoopVoice_JitterPut(&j, 70, frame), "jitter put 70 after long gap");
    Check(CoopVoice_JitterGet(&j, out) == 1 && All(out, COOP_VOICE_FRAME_SAMPLES, 70), "jitter restarts at 70");
    Check(!CoopVoice_JitterGet(&j, out), "jitter empty after restart");
}

// RMS of the last `count` samples of a 16 kHz sine after the filter has settled.
static float FilteredRms(CoopVoiceRadio* radio, float hz, float amp, int frames) {
    const float pi = 3.14159265358979323846f;
    int16_t buf[COOP_VOICE_FRAME_SAMPLES];
    double sum = 0.0;
    int n;
    int i;

    for (n = 0; n < frames; n++) {
        for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
            int index = n * COOP_VOICE_FRAME_SAMPLES + i;
            float v = amp * sinf(2.0f * pi * hz * (float) index / (float) COOP_VOICE_RATE);

            buf[i] = (int16_t) lrintf(v);
        }
        CoopVoice_RadioFrame(radio, buf, COOP_VOICE_FRAME_SAMPLES);
    }
    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        double v = (double) buf[i];

        sum += v * v;
    }
    return (float) sqrt(sum / (double) COOP_VOICE_FRAME_SAMPLES);
}

static void TestRadio(void) {
    CoopVoiceRadio a;
    CoopVoiceRadio b;
    int16_t buf[COOP_VOICE_FRAME_SAMPLES];
    int16_t first[COOP_VOICE_FRAME_SAMPLES];
    int frames;
    int i;
    float rms1k;
    float rms7k;
    float rms80;
    float dc = 0.0f;
    int peak = 0;
    const float amp1k = 8000.0f;
    const float ampOther = 8000.0f;
    const float ampBig = 30000.0f;

    memset(&a, 0x5A, sizeof(a));
    CoopVoice_RadioInit(&a);
    Check(a.highPassZ1 == 0.0f && a.highPassZ2 == 0.0f && a.lowPassZ1 == 0.0f && a.lowPassZ2 == 0.0f,
          "radio init clears state");
    Check(a.presenceZ1 == 0.0f && a.presenceZ2 == 0.0f && a.envelope == 0.0f && a.held == 0.0f && a.holdCount == 0u,
          "comms filter init clears presence, envelope and hold state");
    Check(a.noiseState != 0u, "comms filter init seeds deterministic static");
    CoopVoice_RadioFrame(NULL, buf, COOP_VOICE_FRAME_SAMPLES);
    CoopVoice_RadioInit(&a);
    CoopVoice_RadioFrame(&a, NULL, COOP_VOICE_FRAME_SAMPLES);
    CoopVoice_RadioFrame(&a, buf, 0);
    CoopVoice_RadioFrame(&a, buf, -1);
    Check(1, "radio null and empty calls are safe");

    // Silence stays silence; DC is removed by the high pass.
    CoopVoice_RadioInit(&a);
    Fill(buf, COOP_VOICE_FRAME_SAMPLES, 0);
    CoopVoice_RadioFrame(&a, buf, COOP_VOICE_FRAME_SAMPLES);
    Check(All(buf, COOP_VOICE_FRAME_SAMPLES, 0), "radio silence stays silence");
    CoopVoice_RadioInit(&a);
    Fill(buf, COOP_VOICE_FRAME_SAMPLES, 20000);
    for (frames = 0; frames < 50; frames++) {
        for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
            buf[i] = 20000;
        }
        CoopVoice_RadioFrame(&a, buf, COOP_VOICE_FRAME_SAMPLES);
    }
    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        dc += fabsf((float) buf[i]);
    }
    dc /= (float) COOP_VOICE_FRAME_SAMPLES;
    Check(dc < 200.0f, "radio high pass removes DC");

    // The pass band passes (with the overdrive's gain); 80 Hz and 7 kHz are cut.
    CoopVoice_RadioInit(&a);
    rms1k = FilteredRms(&a, 1000.0f, amp1k, 50);
    Check(rms1k > amp1k / sqrtf(2.0f) && rms1k < 3.0f * amp1k / sqrtf(2.0f), "radio passes 1 kHz");
    CoopVoice_RadioInit(&a);
    rms80 = FilteredRms(&a, 80.0f, ampOther, 50);
    Check(rms80 < 0.25f * rms1k, "radio cuts 80 Hz");
    CoopVoice_RadioInit(&a);
    rms7k = FilteredRms(&a, 7000.0f, ampOther, 50);
    Check(rms7k < 0.3f * rms1k, "radio cuts 7 kHz");

    // In-game comms character: 8 kHz sample-and-hold gives identical pairs, and 5-bit-style quantisation limits the
    // number of output levels. A 1 kHz voice-band tone still has plenty of levels, so speech stays clear.
    {
        CoopVoiceRadio q;
        int levels[512];
        int levelCount = 0;
        int pairOk = 1;

        CoopVoice_RadioInit(&q);
        for (frames = 0; frames < 20; frames++) {
            for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
                int index = frames * COOP_VOICE_FRAME_SAMPLES + i;
                float v = 9000.0f * sinf(2.0f * 3.14159265358979323846f * 1000.0f * (float) index /
                                         (float) COOP_VOICE_RATE);

                buf[i] = (int16_t) lrintf(v);
            }
            CoopVoice_RadioFrame(&q, buf, COOP_VOICE_FRAME_SAMPLES);
        }
        for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i += 2) {
            int j;
            int seen = 0;

            if (buf[i] != buf[i + 1]) {
                pairOk = 0;
            }
            for (j = 0; j < levelCount; j++) {
                if (levels[j] == buf[i]) {
                    seen = 1;
                    break;
                }
            }
            if (!seen && (levelCount < (int) (sizeof(levels) / sizeof(levels[0])))) {
                levels[levelCount++] = buf[i];
            }
        }
        Check(pairOk, "comms filter sample-and-hold makes identical sample pairs");
        Check((levelCount >= 8) && (levelCount <= 48), "comms filter bit-crush limits output levels");
        Check(buf[10] != 0 || buf[20] != 0 || buf[40] != 0, "comms filter keeps a voice-band tone");
    }

    // Soft saturation: loud input is compressed near 0.86 of full scale and never wraps, quiet input is not clipped.
    CoopVoice_RadioInit(&a);
    for (frames = 0; frames < 50; frames++) {
        for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
            int index = frames * COOP_VOICE_FRAME_SAMPLES + i;
            float v = ampBig * sinf(2.0f * 3.14159265358979323846f * 1000.0f * (float) index / (float) COOP_VOICE_RATE);

            buf[i] = (int16_t) lrintf(v);
        }
        CoopVoice_RadioFrame(&a, buf, COOP_VOICE_FRAME_SAMPLES);
    }
    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        int v = buf[i] < 0 ? -buf[i] : buf[i];

        if (v > peak) {
            peak = v;
        }
    }
    Check(peak <= 29500 && peak > 24000, "radio soft saturation bounds loud input");

    // Filter state is kept from frame to frame and reset by CoopVoice_RadioInit.
    CoopVoice_RadioInit(&a);
    buf[0] = 9000;
    for (i = 1; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        buf[i] = 0;
    }
    CoopVoice_RadioInit(&b);
    CoopVoice_RadioFrame(&b, buf, COOP_VOICE_FRAME_SAMPLES);
    memcpy(first, buf, sizeof(first));
    CoopVoice_RadioInit(&a);
    buf[0] = 9000;
    for (i = 1; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        buf[i] = 0;
    }
    CoopVoice_RadioFrame(&a, buf, COOP_VOICE_FRAME_SAMPLES);
    Check(memcmp(buf, first, sizeof(first)) == 0, "radio fresh state gives the same first frame");
    Check(!All(first, COOP_VOICE_FRAME_SAMPLES, 0), "radio impulse gives output");
    // Running more input and then resetting gives the fresh result again.
    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        buf[i] = 12000;
    }
    CoopVoice_RadioFrame(&a, buf, COOP_VOICE_FRAME_SAMPLES);
    CoopVoice_RadioInit(&a);
    buf[0] = 9000;
    for (i = 1; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        buf[i] = 0;
    }
    CoopVoice_RadioFrame(&a, buf, COOP_VOICE_FRAME_SAMPLES);
    Check(memcmp(buf, first, sizeof(first)) == 0, "radio init resets the filter state");
}

int main(void) {
    TestPackets();
    TestPrivatePackets();
    TestCompressionGateBeep();
    TestPrivateTargets();
    TestPrivateRoute();
    TestRouting();
    TestPrivateKeys();
    TestGain();
    TestSpeaking();
    TestJitter();
    TestRadio();
    printf("%s %d checks, %d failed\n", sFailed == 0 ? "PASS" : "FAIL", sChecks, sFailed);
    return sFailed == 0 ? 0 : 1;
}
