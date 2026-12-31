// SPDX-License-Identifier: MPL-2.0
#include "map.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>

#include "../platform.h"
#include "side_view.h"

namespace hud {

namespace {

constexpr float kLost = -1e9f, kPin = 34, kHeadTall = 60, kHeadUp = 30, kHead = 25, kSignTall = 54, kFadeEdge = 60;
constexpr float kStoreyFade = 0.35f, kStoreyWait = 0.25f, kFaint = 0.35f, kSure = 2, kFoot = 0.4f, kGone = -900;
constexpr int kGroups = 6;
constexpr uint32_t kWhite = 0xFFFFFF;

enum Icon : int { kPipe = art::kSigns, kLift, kIcons };
using Icons = std::array<ImagePtr, kIcons>;

// Rooms whose shapes are no place to walk in, or whose map would tell too much
bool has_map(std::string_view room) {
    for (const std::string_view no : {"bos_", "an3_16", "mac_22", "aa", "mg"})
        if (room.starts_with(no)) return false;
    return !room.empty();
}

ImagePtr image_of(const art::Picture& p) {
    std::vector<uint8_t> out(p.pixels.size() * 4);
    memcpy(out.data(), p.pixels.data(), out.size());
    return p.pixels.empty() ? nullptr : Image::straight(p.w, p.h, std::move(out));
}

void rectangle(Outline& to, float x, float y, float w, float h) {
    to.push_back({{x, x + w, x + w}, {y, y, y + h}});
    to.push_back({{x, x + w, x}, {y, y + h, y + h}});
}

ImagePtr pipe() {
    Raster to(120, 130);
    Outline lip, tube, light;
    rectangle(tube, 22, 40, 76, 86), rectangle(lip, 8, 8, 104, 36), rectangle(light, 20, 14, 14, 24), rectangle(light, 34, 48, 12, 74);
    for (const Outline& s : {tube, lip}) to.fill(to.mask(s, 4), 0x1C4A20), to.fill(to.mask(s), 0x3F9A46);
    to.fill(to.mask(light), 0x9CDC96);
    return to.take();
}

ImagePtr lift() {
    Raster to(100, 130);
    Outline plate, arrows{{{50, 80, 20}, {18, 56, 56}}, {{50, 80, 20}, {112, 74, 74}}};
    rectangle(plate, 6, 6, 88, 118);
    to.fill(to.mask(plate, 5), 0x24344A), to.fill(to.mask(plate), 0x5478A8), to.fill(to.mask(arrows), kWhite);
    return to.take();
}

ImagePtr plain(uint32_t rgb) { return std::make_shared<Image>(1, 1, std::vector<uint8_t>{(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb, 255}); }

// Paper that gets lighter towards one side: over what goes on beyond the map's field
ImagePtr edge(int side) {
    constexpr int n = 32;
    const bool across = side < 2;
    std::vector<uint8_t> p;
    for (int i = 0; i < n; i++) {
        const float t = 1 - ((side & 1 ? n - 1 - i : i) + 0.5f) / n, a = t * t * (3 - 2 * t);
        for (const uint32_t c : {kPaper >> 16 & 255, kPaper >> 8 & 255, kPaper & 255, 255u}) p.push_back((uint8_t)std::lround((float)c * a));
    }
    return std::make_shared<Image>(across ? n : 1, across ? 1 : n, std::move(p));
}

class Work {
public:
    Work() : thread_([this] { loop(); }) {}
    ~Work() {
        {
            const std::lock_guard lock(mutex_);
            closed_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    // `job` runs on the map's thread and says what the app's thread has to do with it.
    void run(std::function<std::function<void()>()> job) {
        {
            const std::lock_guard lock(mutex_);
            jobs_.push_back(std::move(job));
        }
        wake_.notify_all();
    }
    void take() {
        for (;;) {
            std::function<void()> next;
            {
                const std::lock_guard lock(mutex_);
                if (done_.empty()) return;
                next = std::move(done_.front());
                done_.pop_front();
            }
            next();
        }
    }
    void finish() {
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [this] { return jobs_.empty() && !busy_; });
    }

private:
    void loop() {
        platform::set_thread_name("level map");
        platform::set_background_priority(platform::thread_id(), true);
        std::unique_lock lock(mutex_);
        for (;;) {
            wake_.wait(lock, [this] { return closed_ || !jobs_.empty(); });
            if (closed_) return;
            const auto job = std::move(jobs_.front());
            jobs_.pop_front();
            busy_ = true;
            lock.unlock();
            auto then = job();
            lock.lock();
            busy_ = false;
            done_.push_back(std::move(then));
            wake_.notify_all();
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<std::function<void()>()>> jobs_;
    std::deque<std::function<void()>> done_;
    bool closed_ = false, busy_ = false;
    std::thread thread_;
};

struct View {  // a drawn map
    uint32_t look = 0;
    uint64_t depth = 0;
    bool deep = false;
    Ground ground;
    std::shared_ptr<const Storeys> storeys;
    RoomPlan plan;
    Rect extent;
    bool hides(float x, float y, float z) const;
};

// Is it in a part of the room that is drawn pale?
bool View::hides(float x, float y, float z) const {
    if (deep) return storeys->hides(plan, x, y, z);
    float best = kMost;
    bool other = false;
    for (size_t i = 0; i < ground.kinds.size(); i++) {
        const float* f = &ground.floor[9 * i];
        if (ground.kinds[i] == Obstacle || std::min({f[0], f[3], f[6]}) > x || std::max({f[0], f[3], f[6]}) < x) continue;
        const bool pale = plan.fate[i] == Storeys::Other;
        const float below = std::min({f[2], f[5], f[8]}) - z + (pale ? 1 : 0);  // of two at nearly the same height the player's own counts
        if (below < -1.5f || below > best) continue;
        best = below, other = pale;
    }
    return other;
}

struct Point { float x, y, z; };
Point on_map(bool deep, const float (&p)[3]) { return deep ? Point{p[0] * kSmaller, p[1] * kSmaller, p[2] * kSmaller} : Point{p[0] * kSmaller, 0, -p[1] * kSmaller}; }

struct Want {
    int icon;
    float place[3];
    bool operator==(const Want&) const = default;
};

struct Marker {
    ImagePtr icon;
    float x = 0, y = 0, tall = 0, reach = 0, shown_x = kLost, shown_y = 0, strength = 1;
    int n = 1, storey = 0;
    bool faint = false;
    float wide() const { return tall * (float)icon->w / (float)icon->h; }
};

float covered(const Marker& o, float x, float y, float wide, float tall) {
    const float w = std::min(o.x + o.wide() / 2, x + wide / 2) - std::max(o.x - o.wide() / 2, x - wide / 2), h = std::min(o.y + o.tall / 2, y + tall / 2) - std::max(o.y - o.tall / 2, y - tall / 2);
    return w <= 0 || h <= 0 ? 0 : 100 * w * h / std::min(wide * tall, o.wide() * o.tall);
}
float slide(float at, float room) { return room <= 0 ? room / 2 : std::clamp(at, 0.0f, room); }
float within(float v, float edge, float room) { return std::max(edge, std::min(room - edge, v)); }

}  // namespace

struct RoomMap::Page {
    Rooms rooms;  // the map's thread
    bool open = false;
    Icons icons{};
    std::array<ImagePtr, 4> edges{edge(0), edge(1), edge(2), edge(3)};
    ImagePtr mover;
    uint32_t mover_tone = 0;

    char room[32] = {};
    std::shared_ptr<const Room> its;           // ways and things
    std::shared_ptr<const Live> live;
    State now{};
    float w = 0, h = 0, unit = 0;
    Tones tones{};
    std::shared_ptr<const View> view, before;
    bool building = false, off_map = false;
    float fade = 1, waited = 0, astray = 0, mx = kLost, mz = 0, gather = 1;
    int storey = 0;
    std::vector<Want> wanted;
    const View* marked = nullptr;
    std::vector<Marker> markers, people;
    size_t people_shown = 0;
    std::shared_ptr<const Live> peopled;
    Work work;  // the last one: its thread ends before anything else goes

    void enter(const char* name);
    void look(float seconds);
    void build(int to);
    std::vector<Want> wants(bool persons) const;
    void mark();
    void crowd();
    void place(float seconds);
    std::vector<Sprite> draw(float seconds);
    Point player() const { return on_map(view->deep, now.place); }
    int storey_of(const View& v, const Point& p) const { return v.deep ? v.storeys->storey(p.x, p.y, p.z, 0, 0) : 0; }
};

void RoomMap::Page::enter(const char* name) {
    memset(room, 0, sizeof room);
    strncpy(room, name, sizeof room - 1);
    its = nullptr, live = peopled = nullptr, view = before = nullptr, now = {};
    building = off_map = false, fade = 1, waited = astray = 0, mx = kLost, gather = 1, storey = 0;
    wanted.clear(), markers.clear(), people.clear(), people_shown = 0, marked = nullptr;
    if (!has_map(room)) return;
    work.run([this, name = std::string(room)]() -> std::function<void()> {
        auto r = std::make_shared<Room>();
        if (open) rooms.read(name, *r);
        return [this, r, name, there = open] {
            if (there && name == room) its = r;
        };
    });
}

void RoomMap::Page::build(int to) {
    building = true;
    // The field stays where it is when something of the room changes.
    const std::optional<Rect> was = view && view->deep == now.deep ? std::optional(view->extent) : std::nullopt;
    work.run([this, live = live, s = now, was, to, name = std::string(room), w = w, h = h, unit = unit, tones = tones, old = view]() -> std::function<void()> {
        auto v = std::make_shared<View>();
        v->look = live->look, v->deep = s.deep, v->depth = depth_key(*live, s.place[2]);
        std::vector<uint8_t> fate;
        if (old && old->deep && s.deep && old->look == v->look) {
            v->ground = old->ground, v->storeys = old->storeys;
        } else {
            v->ground = s.deep ? ground_from_above(*live) : side_view(*live, s.place[2], fate);
            v->storeys = s.deep ? std::make_shared<const Storeys>(v->ground) : std::make_shared<const Storeys>();
        }
        v->extent = extent(v->ground);
        if (was && v->extent.w > 0) {
            const float x = std::min(was->x, v->extent.x), y = std::min(was->y, v->extent.y);
            v->extent = {x, y, std::max(was->right(), v->extent.right()) - x, std::max(was->bottom(), v->extent.bottom()) - y};
        }
        const Point p = on_map(s.deep, s.place);
        const int storey = !s.deep ? 0 : to >= 0 ? std::min(to, (int)v->storeys->cuts().size()) : v->storeys->storey(p.x, p.y, p.z, 0, 0);
        if (v->extent.w > 0) v->plan = room_plan(v->ground, v->extent, *v->storeys, storey, s.deep ? nullptr : &fate, tones, w, h, unit);
        return [this, v, name, storey] {
            if (name != room) return;
            building = false;
            this->storey = storey, waited = 0;
            // A view that becomes another one without anything to see stays away; so does the first one.
            before = v->plan.image && view && view->plan.image ? view : nullptr;
            fade = before ? 0 : 1;
            if (!view || view->deep != v->deep || view->plan.scale != v->plan.scale || view->plan.x != v->plan.x || view->plan.z != v->plan.z) mx = kLost, people_shown = 0;
            view = v, peopled = nullptr;
        };
    });
}

void RoomMap::Page::look(float seconds) {
    if (fade < 1 && (fade = std::min(1.0f, fade + seconds / kStoreyFade)) == 1) before = nullptr;
    if (!live || building || fade < 1) return;
    if (!view || view->look != live->look || view->deep != now.deep || (!now.deep && view->depth != depth_key(*live, now.place[2]))) return build(-1);
    if (!view->deep || view->storeys->cuts().empty()) return;
    const Point p = player();
    const int at = view->storeys->storey(p.x, p.y, p.z, storey, Storeys::kSlack);
    waited = at == storey ? 0 : waited + seconds;
    if (waited >= kStoreyWait) build(at);
}

std::vector<Want> RoomMap::Page::wants(bool persons) const {
    std::vector<Want> out;
    const auto put = [&](int icon, const float (&p)[3]) {
        if (p[1] > kGone) out.push_back({icon, {std::round(p[0]), std::round(p[1]), std::round(p[2])}});
    };
    const auto done = [&](const Thing& t) { return t.flag >= 0 && now.flag((uint32_t)t.flag); };
    if (persons) {
        for (const Live::Being& b : live->people) {
            const auto is = [&](Thing::Kind kind) { return std::ranges::any_of(its->things, [&](const Thing& t) { return t.kind == kind && !b.name.empty() && t.name == b.name; }); };
            if (!b.hidden && is(Thing::Person) && !is(Thing::Shop)) put((int)art::Sign::People, b.place);
        }
        return out;
    }
    for (const Way& w : its->ways) {
        // What the story hasn't opened yet isn't shown, nor what only Tippi finds.
        const uint32_t on = w.kind == Way::Pipe ? now.pipes_on : now.doors_on;
        if ((w.kind != Way::Door && w.kind != Way::Pipe && w.kind != Way::Lift) || (w.kind != Way::Lift && w.row >= 0 && w.row < 32 && !(on >> w.row & 1))) continue;
        Box b = live->box(w.shape[view->deep]);
        if (!b.there()) b = live->box(w.shape[!view->deep]);
        if (b.there()) put(w.kind == Way::Door ? (int)art::Sign::Door : w.kind == Way::Pipe ? (int)kPipe : (int)kLift, {b.middle(0), b.low[1], b.middle(2)});
    }
    std::vector<std::string_view> had;  // the script names some twice, for different times
    for (const Thing& t : its->things) {
        const bool item = t.kind == Thing::Item, keeper = t.kind == Thing::Shop;
        if (t.kind == Thing::Block || t.kind == Thing::Person || done(t) || (item && t.flag < 0) || std::ranges::count(had, t.name)) continue;
        const Live::Being* const b = live->find(keeper ? live->people : item ? live->items : live->objects, t.name);
        if (!b || (b->hidden && !keeper)) continue;
        had.push_back(t.name);
        put((int)(keeper ? art::Sign::Shop : item || t.kind == Thing::Chest ? art::Sign::Things : t.kind == Thing::Save ? art::Sign::Save : art::Sign::Places), b->place);
    }
    return out;
}

void RoomMap::Page::mark() {
    std::vector<Want> all = wants(false);
    if (marked == view.get() && all == wanted) return;
    std::vector<Marker> old;
    if (marked == view.get()) old.swap(markers);
    wanted = std::move(all), marked = view.get();
    markers.clear();
    const RoomPlan& p = view->plan;
    const float w = (float)p.image->w, h = (float)p.image->h, tall = kSignTall * unit;
    for (const Want& one : wanted) {
        if (!icons[(size_t)one.icon]) continue;
        const Point at = on_map(view->deep, one.place);
        Marker k;
        k.icon = icons[(size_t)one.icon], k.tall = tall, k.reach = tall / 2;
        const float x = within(p.px(at.x), tall / 2, w), y = within(p.py(at.z) - kFoot * tall, tall / 2, h);
        const auto same = std::ranges::find_if(markers, [&](const Marker& o) { return o.icon == k.icon && std::hypot(o.x - x, o.y - y) < tall * 0.8f; });
        if (same != markers.end()) {
            same->n++;
            continue;
        }
        float least = kMost;
        for (int turn = 0; turn < 5; turn++) {
            const float try_x = x + (turn == 3 ? -tall : turn == 4 ? tall : 0), try_y = y + (turn == 1 ? -tall : turn == 2 ? tall : 0);
            if (try_x < tall / 2 || try_y < tall / 2 || try_x > w - tall / 2 || try_y > h - tall / 2) continue;
            float cost = (float)turn;
            for (const Marker& o : markers) cost += covered(o, try_x, try_y, k.wide(), tall);
            if (cost >= least) continue;
            least = cost, k.x = try_x, k.y = try_y;
        }
        if (least == kMost) k.x = x, k.y = y;
        k.faint = view->hides(at.x, at.y, at.z);
        k.strength = k.faint ? kFaint : 1;
        for (const Marker& o : old)
            if (o.icon == k.icon && std::hypot(o.x - k.x, o.y - k.y) < kPin * unit) k.shown_x = o.shown_x, k.shown_y = o.shown_y, k.strength = o.strength;
        markers.push_back(k);
    }
}

void RoomMap::Page::crowd() {
    const size_t was = people_shown;
    people_shown = 0;
    const RoomPlan& p = view->plan;
    const float w = (float)p.image->w, h = (float)p.image->h, tall = kSignTall * unit, side = 0.6f * tall;
    for (const Want& one : wants(true)) {
        const ImagePtr& icon = icons[(size_t)one.icon];
        if (!icon) continue;
        const Point at = on_map(view->deep, one.place);
        const float px = p.px(at.x), py = p.py(at.z), x = within(px, side, w), y = within(py - kFoot * tall, side, h);
        const int s = storey_of(*view, at);
        const bool faint = px < 0 || px > w || py < 0 || py > h || view->hides(at.x, at.y, at.z);
        const auto end = people.begin() + (ptrdiff_t)people_shown, same = std::find_if(people.begin(), end, [&](const Marker& k) { return k.storey == s && std::hypot(k.x - x, k.y - y) < 50 * unit * gather; });
        if (same != end) {
            same->n++;
            same->x += (x - same->x) / (float)same->n, same->y += (y - same->y) / (float)same->n;
            same->faint &= faint;
            continue;
        }
        if (people_shown == people.size()) people.emplace_back();
        Marker& k = people[people_shown++];
        if (people_shown > was || std::hypot(k.x - x, k.y - y) > 80 * unit) k.shown_x = kLost, k.strength = faint ? kFaint : 1;
        k.icon = icon, k.storey = s, k.faint = faint, k.tall = tall, k.reach = tall * 0.45f, k.x = x, k.y = y, k.n = 1;
    }
}

// Signs keep clear of the player and of each other, and go there smoothly.
void RoomMap::Page::place(float seconds) {
    const RoomPlan& p = view->plan;
    const float hx = mx, hy = mz - kHeadUp * unit, w = (float)p.image->w, h = (float)p.image->h;
    std::vector<Marker*> all;
    for (Marker& k : markers) all.push_back(&k);
    for (size_t i = 0; i < people_shown; i++) all.push_back(&people[i]);
    for (size_t i = 0; i < all.size(); i++) {
        Marker& k = *all[i];
        const bool fixed = i < markers.size();
        k.strength = lerp(k.strength, k.faint ? kFaint : 1, std::min(1.0f, seconds / kStoreyFade * 2));
        float x = k.x, y = k.y;
        const float space = kHead * unit + k.reach;
        if (!fixed || (mx != kLost && std::hypot(x - hx, y - hy) < space)) {
            const float side = fixed ? k.reach : 0.6f * k.tall;
            for (int turn = 0; turn < 6; turn++) {
                const float far = std::hypot(x - hx, y - hy);
                if (mx != kLost && far < space) {
                    x = far < 1 ? hx : hx + (x - hx) * space / far;
                    y = far < 1 ? hy - space : hy + (y - hy) * space / far;
                }
                for (const Marker* o : all) {
                    if (o == &k || turn > 3) continue;
                    const float gap = 0.85f * (k.reach + o->reach), d = std::hypot(x - o->x, y - o->y);
                    if (d >= gap || d < 1) continue;
                    x += (x - o->x) * (gap - d) / d;
                    y += (y - o->y) * (gap - d) / d;
                }
                x = within(x, side, w);
                y = within(y, side, h);
            }
        }
        if (k.shown_x == kLost) {
            k.shown_x = x, k.shown_y = y;
            continue;
        }
        const float dx = x - k.shown_x, dy = y - k.shown_y, far = std::hypot(dx, dy);
        const float share = far < 0.1f ? 1 : std::min(std::min(1.0f, seconds * 10), 360 * unit * seconds / far);
        k.shown_x += dx * share, k.shown_y += dy * share;
    }
}

std::vector<Sprite> RoomMap::Page::draw(float seconds) {
    std::vector<Sprite> out;
    if (!view || !view->plan.image || !its) return out;
    const RoomPlan& p = view->plan;
    const float u = unit, iw = (float)p.image->w, ih = (float)p.image->h;
    // Until the map of the new view is there, the old one stays as it was.
    const bool current = view->deep == now.deep;
    if (current) {
        const Point at = player();
        const Rect& e = view->extent;
        constexpr float kAround = 6;
        const bool off = view->deep ? !view->ground.near(at.x, at.z) : at.x < e.x - kAround || at.x > e.right() + kAround || at.z > e.bottom() + kAround;
        astray = off == off_map ? 0 : astray + seconds;
        if (astray > kSure) off_map = off;
        const float x = within(p.px(at.x), 20 * u, iw), y = std::max(60 * u, std::min(ih - 10 * u, p.py(at.z))), k = mx == kLost ? 1 : std::min(1.0f, seconds * 12);
        mz = mx == kLost ? y : lerp(mz, y, k);
        mx = mx == kLost ? x : lerp(mx, x, k);
        mark();
        if (peopled != live) {
            peopled = live;
            for (crowd(); people_shown > kGroups && gather < 10; crowd()) gather *= 1.3f;
        }
    }
    const float seen_x = mx == kLost ? iw / 2 : mx, seen_y = mx == kLost ? ih / 2 : mz;
    const float left = -slide(seen_x - w / 2, iw - w), top = -slide(seen_y - h * 0.55f, ih - h);
    if (before) {
        // the player is at the same place in both
        const RoomPlan& b = before->plan;
        const Point at = on_map(before->deep, now.place);
        out.push_back({b.image, left + seen_x - b.px(at.x), top + seen_y - b.py(at.z), (float)b.image->w, (float)b.image->h, 1 - fade});
    }
    out.push_back({p.image, left, top, iw, ih, before ? fade : 1});
    for (size_t i = 0; i < live->shapes.size() && current; i++) {
        const Shape& s = *live->shapes[i];
        if (!live->moves[i] || !s.counts(view->deep) || (!view->deep && (s.box.low[2] > now.place[2] || s.box.high[2] < now.place[2]))) continue;
        const Point a = on_map(view->deep, s.box.low), b = on_map(view->deep, s.box.high);
        const float x = p.px(a.x), y = p.py(std::min(a.z, b.z)), wide = p.px(b.x) - x, high = std::max(6 * u, p.py(std::max(a.z, b.z)) - y);
        if (wide >= 6 * u) out.push_back({mover, left + x, top + y, wide, high});
    }
    place(seconds);
    const auto show = [&](const Marker& k) { out.push_back({k.icon, left + k.shown_x - k.wide() / 2, top + k.shown_y - k.tall / 2, k.wide(), k.tall, k.strength, k.n}); };
    for (const Marker& k : markers) show(k);
    for (size_t i = 0; i < people_shown; i++) show(people[i]);
    if (const ImagePtr& head = icons[(size_t)art::Sign::Mario + std::min<size_t>(now.character, 3)]; head && !off_map && mx != kLost) {
        const float tall = kHeadTall * u, wide = tall * (float)head->w / (float)head->h;
        out.push_back({head, left + mx - wide / 2, top + mz - kHeadUp * u - tall / 2, wide, tall});
    }
    const float pad = 15 * u, n = kFadeEdge * u, hidden[4] = {-left - pad, iw + left - w - pad, -top - pad, ih + top - h - pad};
    for (int i = 0; i < 4; i++)
        if (hidden[i] > 0) out.push_back({edges[(size_t)i], i == 1 ? w - n : 0, i == 3 ? h - n : 0, i < 2 ? n : w, i < 2 ? h : n, std::min(1.0f, hidden[i] / (40 * u))});
    return out;
}

RoomMap::RoomMap(std::function<bool(Rooms&)> open, std::function<art::Signs()> signs) : page_(std::make_unique<Page>()) {
    page_->work.run([page = page_.get(), open = std::move(open), signs = std::move(signs)]() -> std::function<void()> {
        page->open = open(page->rooms);
        auto all = std::make_shared<Icons>();
        const art::Signs from = signs();
        for (size_t i = 0; i < from.size(); i++)
            if (ImagePtr one = image_of(from[i])) (*all)[i] = i < art::kFirstHead ? rimmed(one, (float)one->h / 22) : one;
        (*all)[kPipe] = rimmed(pipe(), 5), (*all)[kLift] = rimmed(lift(), 5);
        return [page, all] { page->icons = std::move(*all), page->marked = nullptr, page->peopled = nullptr; };
    });
}
RoomMap::~RoomMap() = default;

void RoomMap::finish() { page_->work.finish(); }

std::string RoomMap::describe() const {
    const Page& p = *page_;
    if (!has_map(p.room) || !p.view || !p.view->plan.image || !p.its) return "no map";
    constexpr const char* kNames[kIcons] = {"door", "shop", "people", "places", "things", "save", "mario", "peach", "bowser", "luigi", "pipe", "lift"};
    const View& v = *p.view;
    const Point at = on_map(v.deep, p.now.place);
    std::string out = std::string(v.deep ? "3D" : "2D") + " look " + std::to_string(v.look) + " faces " + std::to_string(v.ground.kinds.size()) + " pale " + std::to_string(std::ranges::count(v.plan.fate, Storeys::Other)) + " storey " + std::to_string(p.storey) + " of " +
                      std::to_string(v.storeys->cuts().size() + 1) + " field " + std::to_string(v.plan.image->w) + 'x' + std::to_string(v.plan.image->h) + " scale " + std::to_string((int)std::lround(v.plan.scale * 10)) + " from " + std::to_string((int)v.extent.x) + ' ' + std::to_string((int)v.extent.y) + " to " + std::to_string((int)v.extent.right()) + ' ' + std::to_string((int)v.extent.bottom()) + " at " + std::to_string((int)std::lround(at.x / 5) * 5) + ' ' + std::to_string((int)std::lround(at.z / 5) * 5) + (p.off_map ? " off" : "") + (v.hides(at.x, at.y, at.z) ? " hidden" : "");
    const auto tell = [&](const Marker& k) {
        for (size_t i = 0; i < kIcons; i++)
            if (p.icons[i] == k.icon) out += std::string(" ") + kNames[i] + (k.n > 1 ? "*" + std::to_string(k.n) : "") + (k.faint ? "~" : "");
    };
    for (const Marker& k : p.markers) tell(k);
    for (size_t i = 0; i < p.people_shown; i++) tell(p.people[i]);
    return out;
}

std::vector<Sprite> RoomMap::show(const char* room, const State& s, const std::shared_ptr<const Live>& live, const Tones& tones, float w, float h, float unit, float seconds) {
    Page& p = *page_;
    p.work.take();
    if (strcmp(room, p.room) != 0 || w != p.w || h != p.h || unit != p.unit) p.w = w, p.h = h, p.unit = unit, p.enter(room);
    if (!has_map(p.room)) return {};
    p.tones = tones;
    if (const uint32_t tone = mix(tones[0], tones[1], 0.8f); !p.mover || tone != p.mover_tone) p.mover = plain(tone), p.mover_tone = tone;
    if (live && s.in_room() && !strcmp(s.room, p.room) && !strcmp(live->room, p.room)) p.now = s, p.live = live;
    p.look(seconds);
    return p.draw(seconds);
}

}  // namespace hud
