// A plan as bytes and back (see plan.h). Every list is its length and then its elements.
#include "plan.h"

#include <cstdio>
#include <cstring>

#include "../disc/crypto.h"
#include "loader.h"

namespace recomp {
namespace {

class Writer {
public:
    std::string all;
    void number(uint32_t v) { all.append((const char*)&v, sizeof v); }
    void text(const std::string& s) { number((uint32_t)s.size()), all += s; }
    void words(const std::vector<uint32_t>& v) { number((uint32_t)v.size()), all.append((const char*)v.data(), v.size() * sizeof v[0]); }
    template <class List, class One>
    void list(const List& l, One one) {
        number((uint32_t)l.size());
        for (const auto& x : l) one(x);
    }
};

class Reader {
public:
    explicit Reader(std::string_view all) : rest_(all) {}
    bool complete() const { return good_ && rest_.empty(); }
    uint32_t number() {
        uint32_t v = 0;
        take(&v, sizeof v);
        return v;
    }
    std::string text() {
        std::string s(room(number(), 1), 0);
        take(s.data(), s.size());
        return s;
    }
    std::vector<uint32_t> words() {
        std::vector<uint32_t> v(room(number(), sizeof(uint32_t)));
        take(v.data(), v.size() * sizeof v[0]);
        return v;
    }
    template <class One>
    void list(One one) {
        for (size_t n = room(number(), sizeof(uint32_t)); n && good_; n--) one();
    }

private:
    size_t room(size_t n, size_t each) {  // what ends too early isn't worth any memory
        if (n > rest_.size() / each) good_ = false;
        return good_ ? n : 0;
    }
    void take(void* to, size_t n) {
        if (n > rest_.size()) good_ = false;
        if (!good_ || !n) return;
        memcpy(to, rest_.data(), n);
        rest_.remove_prefix(n);
    }
    std::string_view rest_;
    bool good_ = true;
};

}  // namespace

std::string sha1_hex(std::string_view s) {
    uint8_t h[20];
    disc::sha1((const uint8_t*)s.data(), s.size(), h);
    char hex[41];
    for (int k = 0; k < 20; k++) snprintf(hex + 2 * k, 3, "%02x", h[k]);
    return hex;
}

std::string Plan::write() const {
    Writer w;
    const auto number = [&](uint32_t v) { w.number(v); };
    w.text(code_mark());
    w.list(noted.hardware, number);
    w.list(prog.areas, [&](const Program::Area& x) { w.number(x.lo), w.words(x.words); });
    w.list(prog.jumpTables, [&](const auto& t) { w.number(t.first), w.number(t.second.table), w.words(t.second.targets); });
    w.list(prog.hardware, [&](const auto& h) { w.number(h.first), w.number(h.second.address), w.number(h.second.sure); });
    w.list(prog.checked, number);
    w.list(prog.dataWords, number);
    w.words(prog.entries);
    w.number(prog.sda2), w.number(prog.sda);
    w.list(hooks.functions, number);
    w.list(hooks.sites, [&](const auto& s) { w.number(s.first), w.number(s.second.to), w.number(s.second.when); });
    w.text(cpu), w.text(features), w.text(tune);
    w.list(modules, [&](const std::vector<uint32_t>& m) { w.words(m); });
    w.list(names, [&](const std::string& n) { w.text(n); });
    return std::move(w.all);
}

bool Plan::read(std::string_view all, const std::string& sum) {
    if (sha1_hex(all) != sum) return false;
    Reader r(all);
    if (r.text() != code_mark()) return false;
    const auto into = [&](std::set<uint32_t>& to) {
        r.list([&] { to.insert(to.end(), r.number()); });
    };
    into(noted.hardware);
    r.list([&] {
        const uint32_t lo = r.number();
        std::vector<uint32_t> words = r.words();
        prog.areas.push_back({lo, lo + 4 * (uint32_t)words.size(), std::move(words)});
    });
    r.list([&] {
        Program::JumpTable& t = prog.jumpTables[r.number()];
        t.table = r.number(), t.targets = r.words();
    });
    r.list([&] {
        Program::Hardware& h = prog.hardware[r.number()];
        h.address = r.number(), h.sure = r.number();
    });
    into(prog.checked);
    into(prog.dataWords);
    prog.entries = r.words();
    prog.sda2 = r.number(), prog.sda = r.number();
    into(hooks.functions);
    r.list([&] {
        Hooks::Site& s = hooks.sites[r.number()];
        s.to = r.number(), s.when = r.number();
    });
    cpu = r.text(), features = r.text(), tune = r.text();
    r.list([&] { modules.push_back(r.words()); });
    r.list([&] { names.push_back(r.text()); });
    return r.complete() && names.size() == modules.size();
}

}  // namespace recomp
