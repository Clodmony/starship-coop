#include "update_internal.h"

#if defined(COOP_IN_GAME_UPDATE)

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace CoopUpdate {
namespace {

constexpr uint32_t kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

uint32_t RotateRight(uint32_t value, int bits) {
    return (value >> bits) | (value << (32 - bits));
}

class Sha256 {
  public:
    Sha256() {
        mState = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    }

    void Update(const uint8_t* data, size_t length) {
        for (size_t i = 0; i < length; ++i) {
            mBuffer[mBufferLength++] = data[i];
            if (mBufferLength == 64) {
                Transform(mBuffer.data());
                mTotalBytes += 64;
                mBufferLength = 0;
            }
        }
    }

    std::array<uint8_t, 32> Finish() {
        const uint64_t totalBits = (mTotalBytes + mBufferLength) * 8;
        mBuffer[mBufferLength++] = 0x80;
        if (mBufferLength > 56) {
            while (mBufferLength < 64) {
                mBuffer[mBufferLength++] = 0;
            }
            Transform(mBuffer.data());
            mBufferLength = 0;
        }
        while (mBufferLength < 56) {
            mBuffer[mBufferLength++] = 0;
        }
        for (int i = 7; i >= 0; --i) {
            mBuffer[mBufferLength++] = static_cast<uint8_t>((totalBits >> (i * 8)) & 0xff);
        }
        Transform(mBuffer.data());

        std::array<uint8_t, 32> digest{};
        for (int i = 0; i < 8; ++i) {
            digest[i * 4] = static_cast<uint8_t>((mState[i] >> 24) & 0xff);
            digest[i * 4 + 1] = static_cast<uint8_t>((mState[i] >> 16) & 0xff);
            digest[i * 4 + 2] = static_cast<uint8_t>((mState[i] >> 8) & 0xff);
            digest[i * 4 + 3] = static_cast<uint8_t>(mState[i] & 0xff);
        }
        return digest;
    }

  private:
    void Transform(const uint8_t* block) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) | (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) | static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = RotateRight(w[i - 15], 7) ^ RotateRight(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = RotateRight(w[i - 2], 17) ^ RotateRight(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        uint32_t a = mState[0];
        uint32_t b = mState[1];
        uint32_t c = mState[2];
        uint32_t d = mState[3];
        uint32_t e = mState[4];
        uint32_t f = mState[5];
        uint32_t g = mState[6];
        uint32_t h = mState[7];

        for (int i = 0; i < 64; ++i) {
            const uint32_t s1 = RotateRight(e, 6) ^ RotateRight(e, 11) ^ RotateRight(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t temp1 = h + s1 + ch + kRound[i] + w[i];
            const uint32_t s0 = RotateRight(a, 2) ^ RotateRight(a, 13) ^ RotateRight(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = s0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        mState[0] += a;
        mState[1] += b;
        mState[2] += c;
        mState[3] += d;
        mState[4] += e;
        mState[5] += f;
        mState[6] += g;
        mState[7] += h;
    }

    std::array<uint32_t, 8> mState{};
    std::array<uint8_t, 64> mBuffer{};
    size_t mBufferLength = 0;
    uint64_t mTotalBytes = 0;
};

std::string ToHex(const std::array<uint8_t, 32>& digest) {
    static const char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (uint8_t byte : digest) {
        out.push_back(hex[byte >> 4]);
        out.push_back(hex[byte & 0x0f]);
    }
    return out;
}

} // namespace

std::string Sha256HexInternal(const std::string& data) {
    Sha256 sha;
    sha.Update(reinterpret_cast<const uint8_t*>(data.data()), data.size());
    return ToHex(sha.Finish());
}

bool Sha256FileInternal(const std::string& path, std::string* hex, std::string* error) {
    std::ifstream file(PathFromUtf8(path), std::ios::binary);
    if (!file) {
        if (error != nullptr) {
            *error = "cannot open " + path;
        }
        return false;
    }
    Sha256 sha;
    std::vector<char> buffer(1024 * 1024);
    while (file) {
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = file.gcount();
        if (got > 0) {
            sha.Update(reinterpret_cast<const uint8_t*>(buffer.data()), static_cast<size_t>(got));
        }
    }
    if (!file.eof()) {
        if (error != nullptr) {
            *error = "cannot read " + path;
        }
        return false;
    }
    if (hex != nullptr) {
        *hex = ToHex(sha.Finish());
    }
    return true;
}

} // namespace CoopUpdate

#endif
