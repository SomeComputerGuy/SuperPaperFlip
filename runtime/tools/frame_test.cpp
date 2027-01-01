// Where the window opens again after a restart (desktop/frame.h).
#include <string>

#include "desktop/frame.h"

using desktop::windows::Options;

namespace {

// a window as SDL tells of it, looked at every 50 ms
struct Window {
    Options place;
    Uint64 ms = 1000;
    SDL_WindowFlags flags = 0;
    SDL_Rect at{};

    void is(SDL_WindowFlags now, SDL_Rect where, Uint64 during = 1000) {
        flags = now, at = where;
        for (const Uint64 end = ms + during; ms < end; ms += 50) place.follow({flags, at, ms});
    }
    Options closed(SDL_Rect display = {0, 0, 1920, 1080}) const { return place.of({flags, at, ms}, &display); }
};

bool is(const Options& o, int x, int y, int width, int height, bool maximized, bool fullscreen) {
    return o.x == x && o.y == y && o.width == width && o.height == height && o.maximized == maximized && o.fullscreen == fullscreen;
}

}  // namespace

void window_places(void (*check)(bool ok, const char* what)) {
    constexpr SDL_WindowFlags kFull = SDL_WINDOW_FULLSCREEN, kMax = SDL_WINDOW_MAXIMIZED, kMin = SDL_WINDOW_MINIMIZED;
    constexpr SDL_Rect kNormal{300, 200, 1000, 700}, kLarge{-8, -8, 1936, 1056}, kAll{0, 0, 1920, 1080};

    Window w;
    w.is(0, kNormal);
    check(is(w.closed(), 300, 200, 1000, 700, false, false), "a window opens where it was");
    w.is(0, {310, 220, 1100, 800}, 50);
    check(is(w.closed(), 310, 220, 1100, 800, false, false), "also right after it was moved");

    w = {}, w.is(0, kNormal), w.is(kMax, kLarge);
    check(is(w.closed(), 300, 200, 1000, 700, true, false), "a maximised one keeps its normal size and place");
    w.is(kFull, kAll);
    check(is(w.closed(), 300, 200, 1000, 700, true, true), "and that it was maximised, in full screen");
    w.is(0, kLarge, 100), w.is(kMax, kLarge);
    check(is(w.closed(), 300, 200, 1000, 700, true, false), "also back from there, with a moment in between");
    w.is(kMin | kMax, {-32000, -32000, 160, 28});
    check(is(w.closed(), 300, 200, 1000, 700, true, false), "also minimised");
    w.is(0, kNormal);
    check(is(w.closed(), 300, 200, 1000, 700, false, false), "until it is made normal again");

    w = {}, w.is(0, kNormal), w.is(0, {250, 150, 1400, 900}, 100), w.is(kFull, kAll);
    check(is(w.closed(), 300, 200, 1000, 700, false, true), "sizes on the way to full screen do not count");
    w = {}, w.is(0, kNormal), w.is(kFull, {1920, 0, 2560, 1440});
    check(is(w.closed({1920, 0, 2560, 1440}), 2700, 370, 1000, 700, false, true), "on another display it is in the middle of that one");
    w = {}, w.is(kFull, kAll);
    check(is(w.closed(), 320, 180, 1280, 720, false, true), "one that was never normal, too");
    w = {}, w.place.opened({SDL_WINDOW_HIDDEN, kNormal, 0}), w.is(SDL_WINDOW_HIDDEN, kNormal), w.is(kFull, kAll);
    check(w.place.placed() && is(w.closed(), 300, 200, 1000, 700, false, true), "one that opens in full screen knows the normal one that it was made as");
    w = {}, w.place.maximized = true, w.place.opened({SDL_WINDOW_HIDDEN | kMax, kLarge, 0}), w.is(SDL_WINDOW_HIDDEN | kMax, kLarge);
    check(w.closed().maximized && !w.closed().placed(), "one that was not shown yet stays as it was asked for");

    w = {}, w.is(0, {-900, 40, 1000, 700}), w.is(kMax, {-1920, 0, 1920, 1080}), w.is(kFull, {-1920, 0, 1920, 1080});
    Options first = w.closed({-1920, 0, 1920, 1080}), next, last;
    first.handed_over = true;
    check(next.take(first.text().c_str()) && is(next, -900, 40, 1000, 700, true, true) && next.handed_over, "the next program gets all of it");
    w = {}, w.place = next, w.is(kFull, {-1920, 0, 1920, 1080});
    check(last.take(w.closed({-1920, 0, 1920, 1080}).text().c_str()) && is(last, -900, 40, 1000, 700, true, true), "and so does the one after that");
    Options other;
    check(other.take(Options().text().c_str()) && !other.placed() && is(other, Options().x, Options().y, 1280, 720, false, false), "a window without a place stays one");
    check(!other.take("") && !other.take("1000 700 5") && !other.take("0 700 5 5 0 0 1") && is(other, Options().x, Options().y, 1280, 720, false, false), "what is no place changes nothing");
}
