// SPDX-License-Identifier: MPL-2.0
// The writers of both files are from The Conduit Recomp (MIT, licenses/LICENSE-conduit.txt), runtime/ios/devices.cpp at
// commit 2e6561533af1, cut down to the entries this game asks for.
#include "settings.h"

#include <cstring>
#include <string>

namespace console {

bool region_of(char letter, Region& region) {
    switch (letter) {
    case 'J': return region = Region::Japan, true;
    case 'E': return region = Region::America, true;
    case 'P': return region = Region::Europe, true;
    case 'K': return region = Region::Korea, true;
    default: return false;
    }
}

uint8_t default_language(Region region) { return region == Region::Japan ? 0 : region == Region::Korea ? 9 : 1; }

std::vector<uint8_t> make_sysconf(const Settings& settings, Region region) {
    enum Type { Big = 1, Small = 2, Byte = 3, Long = 5, Bool = 7 };
    struct Item {
        const char* name;
        Type type;
        std::vector<uint8_t> data;
    };
    const Item items[] = {
        {"IPL.LNG", Byte, {settings.language}},
        {"IPL.AR", Byte, {settings.wide}},
        {"IPL.E60", Byte, {region == Region::Europe}},  // 60 Hz on a PAL console
        {"IPL.PGS", Byte, {settings.progressive}},
        {"IPL.SND", Byte, {settings.sound}},
        {"IPL.SSV", Byte, {0}},           // screen saver off
        {"IPL.CB", Long, {0, 0, 0, 0}},   // what is added to the console's clock
        {"IPL.IDL", Small, {0, 0}},       // WiiConnect24 standby off
        {"IPL.DH", Byte, {0}},            // the picture's horizontal position
        {"BT.DINF", Big, std::vector<uint8_t>(0x461, 0)},  // no Remotes: ours are not connected through Bluetooth
        {"BT.SENS", Long, {0, 0, 0, 3}},
        {"BT.BAR", Byte, {1}},
        {"BT.SPKV", Byte, {0x58}},
        {"BT.MOT", Byte, {1}},
        {"MPLS.MOVIE", Bool, {1}},
    };
    const uint32_t count = sizeof items / sizeof *items;
    std::vector<uint8_t> file(0x4000, 0);
    const auto put16 = [&](uint32_t at, uint32_t v) { file[at] = (uint8_t)(v >> 8), file[at + 1] = (uint8_t)v; };
    memcpy(file.data(), "SCv0", 4);
    put16(4, count);
    uint32_t at = 6 + 2 * (count + 1);
    for (uint32_t i = 0; i < count; i++) {
        const Item& item = items[i];
        put16(6 + 2 * i, at);
        const uint32_t name = (uint32_t)strlen(item.name), size = (uint32_t)item.data.size();
        file[at++] = (uint8_t)(item.type << 5 | (name - 1));
        memcpy(&file[at], item.name, name);
        at += name;
        if (item.type == Big) put16(at, size - 1), at += 2;  // the length of an array less one
        else if (item.type == Small) file[at++] = (uint8_t)(size - 1);
        memcpy(&file[at], item.data.data(), size);
        at += size;
    }
    put16(6 + 2 * count, at);
    memcpy(&file[0x3FFC], "SCed", 4);
    return file;
}

std::vector<uint8_t> make_setting_txt(Region region) {
    static const struct { const char *area, *video, *game; } kinds[] = {
        {"JPN", "NTSC", "JP"}, {"USA", "NTSC", "US"}, {"EUR", "PAL", "EU"}, {"KOR", "NTSC", "KR"}};
    const auto& kind = kinds[(int)region];
    const std::string text = std::string("AREA=") + kind.area + "\r\nMODEL=RVL-001(" + kind.area + ")\r\nDVD=0\r\nMPCH=0x7FFE\r\nCODE=LU\r\n"
                             "SERNO=000000000\r\nVIDEO=" + kind.video + "\r\nGAME=" + kind.game + "\r\n";
    std::vector<uint8_t> file(0x100, 0);
    memcpy(file.data(), text.data(), text.size());
    uint32_t key = 0x73B5DBFA;
    for (uint8_t& c : file) {
        c ^= (uint8_t)key;
        key = key << 1 | key >> 31;
    }
    return file;
}

}  // namespace console
