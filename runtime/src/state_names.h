// The names of the files in the folder of the save states: slot1 to slot5, auto1 and auto2, last, quick, before; each with a picture.
#pragma once
#include <initializer_list>
#include <string>

#include "states.h"

namespace states {

inline std::string file_name(int slot, const char* kind) {
    return (slot == kBeforeSlot ? "before" : slot == kQuickSlot ? "quick" : slot == kLastSlot ? "last" : slot > kSlots ? "auto" + std::to_string(slot - kSlots) : "slot" + std::to_string(slot)) + kind;
}

// beside "slot1.state" and "slot1.png": one that is still written, and the one from before while a restore is not at its end
constexpr const char *kState = ".state", *kPicture = ".png", *kNewState = ".state.new", *kNewPicture = ".new.png", *kStateBefore = ".state.old", *kPictureBefore = ".old.png";

inline bool among(const std::string& name, std::initializer_list<const char*> kinds) {
    for (int slot = 1; slot <= kAllSlots; slot++)
        for (const char* kind : kinds)
            if (name == file_name(slot, kind)) return true;
    return false;
}
inline bool is_file(const std::string& name) { return among(name, {kState, kPicture}); }
inline bool is_unfinished(const std::string& name) { return among(name, {kNewState, kNewPicture, kStateBefore, kPictureBefore}); }

}  // namespace states
