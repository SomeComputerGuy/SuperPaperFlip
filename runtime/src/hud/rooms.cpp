// SPDX-License-Identifier: MPL-2.0
#include "rooms.h"

#include <bit>
#include <cmath>

#include "../art/bytes.h"
#include "../art/picture.h"
#include "../recomp/wii_program.h"

namespace hud {

namespace {

struct Matrix {
    float m[3][4];
    Matrix operator*(const Matrix& b) const {
        Matrix r{};
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 4; j++) r.m[i][j] = m[i][0] * b.m[0][j] + m[i][1] * b.m[1][j] + m[i][2] * b.m[2][j] + (j == 3 ? m[i][3] : 0);
        return r;
    }
};
constexpr int kMostJoints = 20000;
constexpr size_t kMostTriangles = 100000;  // of a file; the largest one has 11502

// The file's things are joints; all offsets count from the end of its header.
struct Joints {
    art::Bytes data;
    Live& out;
    const std::string& wanted;
    int count = 0;
    mutable size_t triangles = 0;
    mutable bool damaged = false;

    std::string text(uint32_t at) const { return at ? data.name(at, 64) : ""; }

    static Matrix turned(const float (&v)[9]) {  // scale, turn in degrees, move
        const float to = 3.14159265358979f / 180, cx = std::cos(v[3] * to), sx = std::sin(v[3] * to), cy = std::cos(v[4] * to), sy = std::sin(v[4] * to), cz = std::cos(v[5] * to), sz = std::sin(v[5] * to);
        return {{{cz * cy * v[0], (cz * sy * sx - sz * cx) * v[1], (cz * sy * cx + sz * sx) * v[2], v[6]}, {sz * cy * v[0], (sz * sy * sx + cz * cx) * v[1], (sz * sy * cx - cz * sx) * v[2], v[7]}, {-sy * v[0], cy * sx * v[1], cy * cx * v[2], v[8]}}};
    }

    void mesh(uint32_t at, const Matrix& m, std::vector<Triangle>& to) const {
        const bool packed = data.u8(at + 3);
        const uint32_t strips = data.u32(at + 4), each = 2 * (uint32_t)std::popcount(data.u32(at + 8)), vertices = data.u32(at + 0xC), places = data.u32(vertices) + 4, shift = data.u32(vertices + 0x44) & 15;
        if (!data.has(at + 0x10, strips, packed ? 8 : 4) || (strips && !each)) return void(damaged = true);
        const auto place = [&](uint32_t strip, uint32_t i, float (&p)[3]) {
            const uint32_t from = places + 6 * data.u16(strip + (packed ? 3 : 4) + each * i);
            float v[3];
            for (uint32_t k = 0; k < 3; k++) v[k] = (float)(int16_t)data.u16(from + 2 * k) / (float)(1 << shift);
            for (int r = 0; r < 3; r++) p[r] = m.m[r][0] * v[0] + m.m[r][1] * v[1] + m.m[r][2] * v[2] + m.m[r][3];
        };
        for (uint32_t s = 0; s < strips && !data.bad(); s++) {
            const uint32_t strip = data.u32(at + 0x10 + (packed ? 8 : 4) * s), n = packed ? data.u16(strip + 1) : data.u32(strip);
            if (!data.has(strip + (packed ? 3 : 4), n, each) || (triangles += n) > kMostTriangles) return void(damaged = true);
            for (uint32_t i = 0; i + 2 < n; i++) {
                Triangle t;
                place(strip, i, t.at[0]), place(strip, i + (i & 1 ? 1 : 2), t.at[1]), place(strip, i + (i & 1 ? 2 : 1), t.at[2]);  // the file has the outer side the other way round than Triangle
                to.push_back(t);
            }
        }
    }

    void joint(uint32_t at, const Matrix& above, int parent, bool inside, uint32_t only, int deep) {
        for (; at && !data.bad() && ++count < kMostJoints && deep < 64; at = data.u32(at + 0x10)) {
            float v[9];
            for (uint32_t i = 0; i < 9; i++) v[i] = data.f32(at + 0x18 + 4 * i);
            const Matrix m = above * turned(v);
            const std::string name = text(data.u32(at));
            const bool in = inside || name == wanted;
            int own = parent;
            uint32_t group = only;
            if (in) {
                const uint32_t mode = data.u32(at + 0x58), parts = data.u32(at + 0x5C);
                // what is there in one of the two views alone goes by the name of its group
                if (!group) group = name.starts_with("A2") || name.starts_with("A_2") ? (uint32_t)Shape::OnlyFlat : name.starts_with("A3") || name.starts_with("A_3") ? Shape::OnlyDeep : (uint32_t)0;
                auto s = std::make_shared<Shape>();
                s->name = name, s->attributes = (mode ? data.u32(mode + 8) : 0) | group, s->on = true;
                if (!data.has(at + 0x60, parts, 8)) return;
                for (uint32_t i = 0; i < parts; i++)
                    if (const uint32_t mesh_at = data.u32(at + 0x64 + 8 * i)) mesh(mesh_at, m, s->triangles);
                for (const Triangle& t : s->triangles)
                    for (const auto& corner : t.at) s->box.add(corner);
                own = (int)out.shapes.size();
                out.shapes.push_back(std::move(s)), out.parents.push_back(parent), out.moves.push_back(false);
            }
            joint(data.u32(at + 0xC), m, own, in, group, deep + 1);
        }
    }
};

}  // namespace

std::shared_ptr<const Live> read_room(const std::string& name, const std::vector<uint8_t>& packed, std::string& err) {
    auto room = std::make_shared<Live>();
    std::vector<uint8_t> files;
    if (!wii::unpack_lz(packed, files, err)) return err = "the room's packed data is damaged", nullptr;
    err = "the room's shapes are damaged";
    const art::Bytes file = art::packed_file(art::Bytes(files), "./dvd/map/" + name + "/map.dat");
    const uint32_t size = file.u32(4), chunks = 0x20 + size + 4 * file.u32(8), count = file.u32(12);
    if (!file.has(0x20, size) || !file.has(chunks, count, 8)) return nullptr;
    for (uint32_t i = 0; i < count; i++) {
        if (file.name(chunks + 8 * count + file.u32(chunks + 8 * i + 4), 32) != "information") continue;
        const art::Bytes data = file.part(0x20, size);
        const uint32_t info = file.u32(chunks + 8 * i);
        const std::string tree = data.u32(info + 12) ? data.name(data.u32(info + 12), 64) : "";
        if (tree.empty()) return err.clear(), room;  // nothing to run into
        Joints joints{data, *room, tree};
        joints.joint(data.u32(info + 4), {{{10, 0, 0, 0}, {0, 10, 0, 0}, {0, 0, 10, 0}}}, -1, false, 0, 0);
        if (data.bad() || joints.damaged || joints.count >= kMostJoints) return nullptr;
        return err.clear(), room;
    }
    return nullptr;
}

}  // namespace hud
