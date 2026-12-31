// SPDX-License-Identifier: MPL-2.0
#include "wii_save.h"

#include <cstddef>
#include <cstring>

namespace console::wii_save {
namespace {

constexpr size_t kBanner = 0xF0C0, kHead = 0x80, kEntry = 0x80, kBlock = 0x40, kLargest = 16 << 20;

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

uint8_t twice(uint8_t x) { return (uint8_t)(x << 1 ^ (x >> 7) * 0x1B); }
uint8_t times(uint8_t x, int n) {
    uint8_t r = 0;
    for (; n; n >>= 1, x = twice(x)) if (n & 1) r ^= x;
    return r;
}

struct Tables {
    uint8_t box[256], back[256];
    Tables() {
        uint8_t p = 1, q = 1;  // p * q = 1 in the field of AES
        do {
            p ^= twice(p);
            q ^= q << 1, q ^= q << 2, q ^= q << 4;
            if (q & 0x80) q ^= 0x09;
            const auto turned = [q](int n) { return (uint8_t)(q << n | q >> (8 - n)); };
            box[p] = q ^ turned(1) ^ turned(2) ^ turned(3) ^ turned(4) ^ 0x63;
        } while (p != 1);
        box[0] = 0x63;
        for (int i = 0; i < 256; i++) back[box[i]] = (uint8_t)i;
    }
};

}  // namespace

void decrypt(const Key& key, Key iv, uint8_t* data, size_t size) {
    static const Tables t;
    uint8_t round[176];
    memcpy(round, key.data(), 16);
    for (int i = 16, r = 1; i < 176; i += 4) {
        uint8_t w[4];
        memcpy(w, round + i - 4, 4);
        if (i % 16 == 0) {
            const uint8_t first = w[0];
            w[0] = t.box[w[1]] ^ (uint8_t)r, w[1] = t.box[w[2]], w[2] = t.box[w[3]], w[3] = t.box[first];
            r = twice((uint8_t)r);
        }
        for (int k = 0; k < 4; k++) round[i + k] = round[i + k - 16] ^ w[k];
    }
    for (; size >= 16; data += 16, size -= 16) {
        Key given, s;
        memcpy(given.data(), data, 16);
        for (int i = 0; i < 16; i++) s[i] = given[i] ^ round[160 + i];
        for (int r = 9; r >= 0; r--) {
            Key moved;
            for (int i = 0; i < 16; i++) moved[(i + 4 * (i % 4)) % 16] = s[i];
            for (int i = 0; i < 16; i++) s[i] = t.back[moved[i]] ^ round[16 * r + i];
            for (int c = 0; r && c < 16; c += 4) {
                const uint8_t a[4] = {s[c], s[c + 1], s[c + 2], s[c + 3]};
                for (int i = 0; i < 4; i++) s[c + i] = times(a[i], 14) ^ times(a[(i + 1) % 4], 11) ^ times(a[(i + 2) % 4], 13) ^ times(a[(i + 3) % 4], 9);
            }
        }
        for (int i = 0; i < 16; i++) data[i] = s[i] ^ iv[i];
        iv = given;
    }
}

bool read_key(const std::vector<uint8_t>& file, Key& key) {
    if (file.size() == key.size()) return memcpy(key.data(), file.data(), key.size()), true;
    int n = 0;
    for (const uint8_t c : file) {
        if (c == ' ' || c == '\r' || c == '\n') continue;
        const int digit = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
        if (digit < 0 || n == 32) return false;
        key[n / 2] = (uint8_t)(n % 2 ? key[n / 2] | digit : digit << 4);
        n++;
    }
    return n == 32;
}

std::string game_of(const std::vector<uint8_t>& f) {
    if (f.size() < kBanner + kHead || be32(&f[kBanner]) != 0x70 || be32(&f[kBanner + 4]) != 0x426B0001) return "";
    std::string id;
    for (int i = 0; i < 4; i++) id += (char)f[kBanner + 0x64 + i];
    return id;
}

bool open(const std::vector<uint8_t>& f, const Key& key, Save& save) {
    save.game = game_of(f);
    if (save.game.empty()) return false;
    size_t at = kBanner + kHead;
    for (uint32_t left = be32(&f[kBanner + 0xC]); left; left--) {
        if (f.size() - at < kEntry || be32(&f[at]) != 0x03ADF17E) return false;
        const uint8_t* entry = &f[at];
        const uint32_t size = be32(entry + 4);
        at += kEntry;
        if (entry[0xA] != 1) continue;  // a folder
        const size_t stored = ((size_t)size + kBlock - 1) / kBlock * kBlock;
        if (size > kLargest || f.size() - at < stored) return false;
        std::vector<uint8_t> data(f.begin() + (ptrdiff_t)at, f.begin() + (ptrdiff_t)(at + stored));
        Key iv;
        memcpy(iv.data(), entry + 0x50, iv.size());
        decrypt(key, iv, data.data(), data.size());
        data.resize(size);
        save.files[std::string((const char*)entry + 0xB, strnlen((const char*)entry + 0xB, 0x40))] = std::move(data);
        at += stored;
    }
    return true;
}

}  // namespace console::wii_save
