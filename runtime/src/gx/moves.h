// SPDX-License-Identifier: MPL-2.0
// Where each object of a picture was in the picture before, for the pictures in between (vk/between.h). The way of an object
// comes from the game's own matrices, so it is exact. Objects are found again as other ports do it (RT64, MIT: matrices of two
// pictures are matched, and one that suddenly moves many times faster has jumped and is not carried on).
#pragma once
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

#include "gx/frame.h"

namespace gx {

// From the clip space of one draw call to that of the picture: x, y and depth are each multiplied and get so much of w.
struct ToPicture {
    std::array<float, 3> times, plus;
    std::array<uint32_t, 8> rows;  // first row of the matrix of each texture coordinate, in `more` of Scene if above its frame's own
};

class Moves {
public:
    // As the shader has it (motion.vert).
    struct Place {
        float clip[4][4];  // the rows of the matrix from the vertex to clip space
        float coord[2][4];
    };
    struct Thing {
        Place now, before;
        uint32_t vertices, vertices_before, unused[2] = {};
    };
    static_assert(sizeof(Thing) == 208);
    struct Draw {              // a call, or a part of it: its objects may differ in alpha
        uint32_t call;         // in Frame::draws
        uint32_t first_thing;  // of the call's first object
        uint32_t first_object, objects;  // in the call
        uint32_t first_index, index_count;
        uint32_t coord;        // word in the vertex: what the texture coordinate is made of; the position's where `from_position`
        int slot;              // of the texture that cuts the shape out, -1: all of it is there
        uint32_t channel;      // of that texture
        float least;           // that it must have
        bool wraps_x, wraps_y;
        bool from_position;
        bool slides;           // over some of its objects
        bool over;             // the scene: it stays where it is
        bool one_coordinate;   // for all its textures
    };
    struct Scene {
        const Frame& frame;
        const std::vector<Pipeline>& pipelines;
        const std::vector<uint32_t>& cached;  // VertexCache::words
        const std::vector<ToPicture>& at;     // of each draw call
        const std::vector<Row>& more;
        const std::vector<bool>& skip;        // draw calls that show the picture itself once more
        uint32_t from, to, over;              // draw calls: of the scene from `from` on, over it from `to` on
        float width, height;                  // of the picture, in the game's pixels
    };
    enum class Way { Moves, First, OtherRoom, OtherView, Jump, Stands };  // why nothing is to be made between the picture before and this one

    Way take(const Scene& scene);
    void forget() { has_before_ = false; }

    std::vector<Thing> things;
    std::vector<Draw> draws;
    std::vector<uint32_t> vertices;  // for draws with Frame's own: this picture's, then those of the one before
    struct Counts {
        uint32_t things = 0, found = 0, seen = 0, jumped = 0, own_vertices = 0, own_found = 0, several_matrices = 0;
    } counts;

private:
    struct Known {
        uint64_t key;
        uint32_t vertices, count;
        uint32_t layout;
        float moved;         // pixels
        std::array<float, 3> first;  // its first vertex
        Place place;
        bool own;
    };
    struct Picture {
        std::vector<Known> things;
        std::vector<std::pair<uint64_t, uint32_t>> order;  // their keys and numbers, sorted
        std::vector<uint32_t> vertices;
        bool flat = false;
    };
    Picture now_, before_;
    bool has_before_ = false;
};

}  // namespace gx
