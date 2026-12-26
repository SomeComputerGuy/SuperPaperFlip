// SPDX-License-Identifier: MIT
// The game's paper figures (the files in a/): their parts, how these move, and pictures of them.
// After noclip.website, Copyright (c) 2018 Jasper St. Pierre: src/PaperMarioTTYD/AnimGroup.ts (licenses/LICENSE-noclip.txt).
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "picture.h"

namespace art {

struct Box {
    float left = 0, bottom = 0, right = 0, top = 0;
    bool empty() const { return right <= left || top <= bottom; }
    void add(const Box& o);
};

class Figure {
public:
    // `file`: a/<name>, `textures`: a/<texture_file()>-; nullptr: damaged. Both are not needed afterwards.
    static std::unique_ptr<Figure> read(const Bytes& file, const Bytes& textures);
    // the name of the file with its textures, without the "-"
    static std::string texture_file(const Bytes& file);

    struct Motion {
        std::string name;
        float from = 0, to = 0;  // in frames, 60 a second
        bool loops = false;
    };
    const std::vector<Motion>& motions() const { return motions_; }
    int motion(const std::string& name) const;  // -1: it has none of this name

    void hide(const std::string& group);  // a part that the game itself takes off

    // Stands as `motion` has it at `time`. false: the file is damaged there.
    bool pose(int motion, float time);
    Box seen() const;  // of the pose, in the game's units; the feet are at 0, 0
    // the pose as the game's camera sees it from the front: `scale` pixels for one unit, `from` seen
    Picture draw(const Box& from, float scale) const;

private:
    struct Node { float v[24]; };
    using Matrix = std::array<float, 12>;
    struct Point { float x, y, z; };
    struct Group { int next, child, shape; uint32_t seen, node; bool own_scale, hidden; std::string name; };
    struct Corner { uint32_t point, colour, place; };
    struct Part { int texture = -1; std::vector<uint32_t> fans; std::vector<Corner> corners; };  // fans: how many corners each has
    struct Shape { std::vector<Part> parts; uint32_t look = 0, hidden = 0; };
    struct Turn { uint8_t add = 0; float move_s = 0, move_t = 0, scale_s = 1, scale_t = 1, angle = 0; };
    struct Base { uint32_t first, wrap; };
    struct PointStep { uint8_t skip; int8_t x, y, z; };
    struct TurnStep { uint8_t skip; int8_t add; float s, t; };
    struct SeenStep { uint8_t skip; int8_t to; };
    struct NodeStep { uint8_t skip; int8_t by, in, out; };
    struct Key {
        float time;
        std::vector<PointStep> points;
        std::vector<TurnStep> turns;
        std::vector<SeenStep> seen;
        std::vector<NodeStep> nodes;
    };
    struct State {
        std::vector<Point> points;
        std::vector<Turn> turns;
        std::vector<uint8_t> seen;
        std::vector<float> nodes;
    };
    struct Placed { Matrix at; int shape; };

    bool read_shapes(const Bytes& b);
    bool read_motions(const Bytes& b);
    bool apply(const Key& key, float part, float length);
    bool place(int group, int parent, const Matrix& at, int deep, size_t& visits);
    Matrix node(uint32_t node, int parent) const;

    std::vector<Shape> shapes_;
    std::vector<Group> groups_;
    std::vector<Base> bases_;
    std::vector<uint32_t> names_, colours_;
    std::vector<std::array<float, 2>> places_;
    std::vector<Picture> textures_;
    std::vector<Motion> motions_;
    std::vector<std::vector<Key>> keys_;
    State still_, now_;
    std::vector<Placed> placed_;
};

}  // namespace art
