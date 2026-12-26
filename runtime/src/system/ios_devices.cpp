// SPDX-License-Identifier: MPL-2.0
// What the system's devices answer (ios.h says where this comes from): the disc drive, the console's files, the title,
// the power button, the clock for the network. Everything the game does not depend on is "success" with an empty result.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>

#include "../runtime.h"
#include "ios.h"
#include "machine.h"

namespace console {
namespace {

constexpr int32_t kNoDevice = -6, kBadRequest = -4;
IosState& state() { return machine.ios; }

std::string text(uint32_t address) { return address ? std::string((const char*)ppc_ptr(cached(address)), strnlen((const char*)ppc_ptr(cached(address)), 63)) : ""; }
void clear(uint32_t address, uint32_t size) { if (address && size) memset(ppc_ptr(cached(address)), 0, size); }

int32_t open(const std::string& path, uint32_t mode) {
    static const char* const devices[] = {"/dev/di", "/dev/es", "/dev/fs", "/dev/stm/immediate", "/dev/stm/eventhook", "/dev/net/kd/request", "/dev/net/kd/time"};
    if (path.starts_with("/dev/")) {
        if (std::find(std::begin(devices), std::end(devices), path) == std::end(devices)) return kNoDevice;
    } else if (!nand::find(path)) {
        return nand::kMissing;
    }
    for (uint32_t i = 0; i < std::size(state().files); i++) {
        IosState::File& f = state().files[i];
        if (f.path[0]) continue;
        f = {};
        snprintf(f.path, sizeof f.path, "%s", path.c_str());
        f.mode = mode;
        return (int32_t)i;
    }
    fatal("the game has too many files open");
}

int32_t file_request(const Request& r, IosState::File& f) {
    std::vector<uint8_t>* data = nand::find(f.path);
    if (!data) return nand::kInvalid;  // deleted while it was open
    const uint32_t size = (uint32_t)data->size();
    switch (r.command) {
    case 3: {
        const uint32_t n = f.position < size ? std::min(r.a[1], size - f.position) : 0;
        if (n) memcpy(ppc_ptr(cached(r.a[0])), data->data() + f.position, n);
        f.position += n;
        return (int32_t)n;
    }
    case 4:
        if ((uint64_t)f.position + r.a[1] > 64 << 20) return nand::kInvalid;
        if (f.position + r.a[1] > size) data->resize(f.position + r.a[1]);
        if (r.a[1]) memcpy(data->data() + f.position, ppc_ptr(cached(r.a[0])), r.a[1]);
        f.position += r.a[1];
        nand::changed(f.path);
        return (int32_t)r.a[1];
    case 5: {
        const int64_t to = (r.a[1] == 0 ? 0 : r.a[1] == 1 ? f.position : size) + (int64_t)(int32_t)r.a[0];
        if (to < 0 || to > size) return nand::kInvalid;
        return (int32_t)(f.position = (uint32_t)to);
    }
    case 6:
        if (r.a[0] != 11) break;
        st32(cached(r.a[3]), size);  // where it ends and where it stands
        st32(cached(r.a[3]) + 4, f.position);
        return 0;
    }
    fatal("the game asks for %u %X of the file %s", r.command, r.a[0], f.path);
}

// Once for each kind: a request that has no effect here.
void note(const char* device, uint32_t command, uint32_t number) {
    static std::set<std::pair<std::string, uint32_t>> noted;
    if (noted.insert({device, number}).second) LOG("[ios] %s: request %u %X has no effect", device, command, number);
}

int32_t drive(const Request& r, IosState::Reply& reply) {
    constexpr int32_t kSuccess = 1, kDriveError = 2;
    constexpr uint32_t kUnknownCommand = 0x052000, kOutside = 0x052100;
    constexpr uint32_t kDiscEnd = 0x460A0000;  // of a disc with one layer, in units of 4 bytes
    if (r.command == 7) {
        if (r.a[0] != 0x8B) note("/dev/di", 7, r.a[0]);  // 8B: opens the partition
        return kSuccess;
    }
    const uint32_t in = cached(r.a[1]), out = r.a[3], out_size = r.a[4];
    switch (r.a[0]) {
    case 0x70:  // the disc's name
        reply.length = 0x20, reply.offset = 0, reply.target = cached(out);
        return kSuccess;
    case 0x71:
        reply.length = std::min(ld32(in + 4), out_size), reply.offset = (uint64_t)ld32(in + 8) << 2, reply.target = cached(out);
        return kSuccess;
    // Two requests that the drive answers with an error. The library of the Korean discs sends them at the start and stops
    // when they succeed.
    case 0x8D:
        if (ld32(in + 8) < kDiscEnd) fatal("the game reads the encrypted disc, at %X", ld32(in + 8));
        state().drive_error = kOutside;
        return kDriveError;
    case 0xA4: state().drive_error = kUnknownCommand; return kDriveError;
    case 0xE0:
        clear(out, out_size);
        if (out_size >= 4) st32(cached(out), state().drive_error);
        state().drive_error = 0;
        return kSuccess;
    case 0x86: break;  // takes back a report of the lid, before every read
    default: note("/dev/di", 6, r.a[0]);
    }
    clear(out, out_size);  // no error, lid closed
    return kSuccess;
}

int32_t title(uint32_t number, const std::vector<Vector>& in, const std::vector<Vector>& out) {
    switch (number) {
    case 0x20:
        if (out.empty()) return kBadRequest;
        st32(out[0].address, 0x00010000), st32(out[0].address + 4, state().title);
        return 0;
    case 0x1D: {  // the folder for its files
        if (in.empty() || out.empty()) return kBadRequest;
        char path[64];
        const int size = snprintf(path, sizeof path, "/title/%08x/%08x/data", ld32(in[0].address), ld32(in[0].address + 4));
        memcpy(ppc_ptr(out[0].address), path, std::min<size_t>(size + 1, out[0].size));
        return 0;
    }
    case 0x08: fatal("the game starts another title; that is not supported yet");
    default:
        note("/dev/es", 7, number);
        for (const Vector& v : out) clear(v.address, v.size);
        return 0;
    }
}

}  // namespace

int32_t carry_out(const Request& r, uint32_t file, IosState::Reply& reply) {
    if (r.command == 1) return open(text(r.a[0]), r.a[1]);
    if (file >= std::size(state().files) || !state().files[file].path[0]) return kBadRequest;
    IosState::File& f = state().files[file];
    const std::string path = f.path;
    if (r.command == 2) return f = {}, path.starts_with("/dev/") ? 0 : nand::closed(path);
    if (!path.starts_with("/dev/")) return file_request(r, f);
    if (r.command != 6 && r.command != 7) return kBadRequest;
    if (path == "/dev/di") return drive(r, reply);
    if (path == "/dev/stm/eventhook") return kNoAnswer;  // until somebody presses reset or power
    std::vector<Vector> in, out;
    if (r.command == 7)
        for (uint32_t i = 0; i < r.a[1] + r.a[2]; i++) (i < r.a[1] ? in : out).push_back({cached(ld32(cached(r.a[3]) + 8 * i)), ld32(cached(r.a[3]) + 8 * i + 4)});
    if (path == "/dev/fs") return r.command == 6 ? nand::control(r.a[0], cached(r.a[1]), cached(r.a[3]), r.a[4]) : nand::control(r.a[0], in, out);
    if (path == "/dev/es" && r.command == 7) return title(r.a[0], in, out);
    if (path == "/dev/stm/immediate" && (r.a[0] == 0x2001 || r.a[0] == 0x2003)) fatal("the game restarts or turns off the console; that is not supported yet");
    note(path.c_str(), r.command, r.a[0]);
    if (r.command == 6) clear(r.a[3], r.a[4]);
    for (const Vector& v : out) clear(v.address, v.size);
    return 0;
}

}  // namespace console
