#include "chooser.h"

#include <filesystem>
#include <memory>
#include <mutex>

#include "controls.h"
#include "desktop.h"
#include "files_menu.h"
#include "rows.h"

namespace desktop::chooser {
namespace {

using namespace menu;
using browse::Want;

struct Choice {
    std::mutex mutex;
    bool done = false, opened = false;
    std::vector<std::string> files;
    std::vector<SDL_DialogFileFilter> kinds;
    std::string at;
};

struct Asked {
    std::string title, name;
    browse::Question question;
    Chosen then;
};

std::shared_ptr<Choice> g_choice;
Asked g_asked;
Uint64 g_start = 0;
bool g_told = false;
size_t g_places_at = 0;  // how deep the page with the places is
size_t g_below = 0;      // how deep the page under the list is
bool g_ours = false;
std::string g_hint;
std::filesystem::path g_late;  // the open folder, while it is still being read
std::vector<std::filesystem::path> g_drives;

void SDLCALL chosen(void* data, const char* const* files, int) {
    const std::unique_ptr<std::shared_ptr<Choice>> choice(static_cast<std::shared_ptr<Choice>*>(data));
    std::lock_guard lock((*choice)->mutex);
    (*choice)->opened = files != nullptr;
    for (; files && *files; files++) (*choice)->files.push_back(*files);
    (*choice)->done = true;
}

std::string buttons_hint() { return controls::choosing_hint(controls::last(), controls::in_menu(controls::last())); }

void take(const Asked& asked, size_t depth, const std::filesystem::path& path) {
    g_places_at = 0;
    g_view.back_to(depth);
    files_menu::look([asked, path]() -> Errands::Then {
        const std::filesystem::path at = browse::chosen(path);
        return [then = asked.then, file = (asked.name.empty() ? at : at / asked.name).string()] { then({file}); };
    });
}

void show(const Asked& asked, size_t depth, std::filesystem::path folder) {
    if (folder.empty()) g_places_at = depth + 1;
    g_view.open([=] {
        const browse::Page page = folder.empty() ? browse::places(asked.question) : browse::look(folder, asked.question);
        if (folder.empty()) g_drives = page.drives;
        g_late = page.late ? folder : std::filesystem::path();
        std::vector<Row> rows = {{.kind = Row::Title, .label = asked.title}};
        g_hint = buttons_hint();
        for (const std::string& words : {page.where, page.note, g_hint})
            if (!words.empty()) rows.push_back({.kind = Row::Note, .label = words});
        for (const browse::Entry& e : page.entries)
            rows.push_back({.kind = Row::Open, .label = e.name + (e.folder && !folder.empty() ? "/" : ""), .hint = folder.empty() ? e.path.string() : "", .act = [=](int) {
                                if (e.folder) show(asked, depth, e.path);
                                else take(asked, depth, e.path);
                            }});
        return rows;
    });
}

void show_ours(const Asked& asked) {
    const browse::Page first = browse::places(asked.question);
    g_ours = true;
    g_places_at = 0;
    g_below = g_view.depth();
    show(asked, g_view.depth(), first.entries.size() == 1 ? first.entries[0].path : std::filesystem::path());
}

std::shared_ptr<Choice>* start(const std::vector<SDL_DialogFileFilter>& kinds, SDL_Folder folder, Asked asked) {
    if (browse::only_ours()) return show_ours(asked), nullptr;
    if (g_choice) return nullptr;
    g_choice = std::make_shared<Choice>();
    g_asked = std::move(asked);
    g_start = SDL_GetTicks();
    g_told = false;
    windows::keep_shown(true);
    g_choice->kinds = kinds;
    const char* at = SDL_GetUserFolder(folder);
    g_choice->at = ((at ? std::filesystem::path(at) : browse::home()) / g_asked.name).string();
    return new std::shared_ptr<Choice>(g_choice);
}

void wait() {
    if (g_told || g_view.asking() || SDL_GetTicks() - g_start < browse::kLate) return;
    g_told = true;
    std::vector<ui::Button> buttons = {{text("opt_cancel"), ui::Button::Cancel}};
    if (browse::kInstead) buttons.push_back({text("pick_here")});
    ask(nullptr, text(browse::kInstead ? "pick_waiting" : "pick_waiting_only"), std::move(buttons), [](int i) {
        const Asked asked = g_asked;
        forget();
        if (i == 1) show_ours(asked);
    });
}

}  // namespace

void open(SDL_Window* window, const std::string& title, const std::vector<SDL_DialogFileFilter>& kinds, browse::Question question, Chosen then) {
    const bool several = question.want != Want::File;
    if (auto* c = start(kinds, SDL_FOLDER_DOWNLOADS, {title, "", std::move(question), std::move(then)}))
        SDL_ShowOpenFileDialog(chosen, c, window, (*c)->kinds.data(), (int)kinds.size(), (*c)->at.c_str(), several);
}

void folder(SDL_Window* window, const std::string& title, browse::Question question, Chosen then) {
    if (auto* c = start({}, SDL_FOLDER_DOCUMENTS, {title, "", std::move(question), std::move(then)})) SDL_ShowOpenFolderDialog(chosen, c, window, (*c)->at.c_str(), false);
}

void save(SDL_Window* window, const std::string& title, const std::vector<SDL_DialogFileFilter>& kinds, const std::string& name, Chosen then) {
    if (auto* c = start(kinds, SDL_FOLDER_DOCUMENTS, {title, name, {.want = Want::Save}, std::move(then)}))
        SDL_ShowSaveFileDialog(chosen, c, window, (*c)->kinds.data(), (int)kinds.size(), (*c)->at.c_str());
}

void tick() {
    static Uint64 next = 0;
    const bool list = g_view.depth() > g_below;
    if (g_ours && !g_view.asking() && !list) g_ours = false;
    if (g_ours && !g_view.asking() && !g_late.empty() && browse::arrived(g_late)) {
        g_late.clear();
        g_view.refill();
    }
    if (g_ours && !g_view.asking() && SDL_GetTicks() >= next) {
        next = SDL_GetTicks() + browse::kAgain;
        if ((g_view.depth() == g_places_at && browse::drives() != g_drives) || buttons_hint() != g_hint) g_view.refill();
    }
    if (!g_choice) return;
    {
        std::lock_guard lock(g_choice->mutex);
        if (!g_choice->done) return wait();
    }
    const auto choice = g_choice;
    const Asked asked = g_asked;
    const bool nobody = choice->files.empty() && SDL_GetTicks() - g_start < browse::kNobody;
    if (g_told) g_view.dismiss();
    forget();
    if (browse::kInstead && (!choice->opened || nobody)) show_ours(asked);
    else if (!choice->files.empty()) asked.then(choice->files);
    else if (!choice->opened) tell_now(text("pc_no_chooser"));
}

void forget() {
    g_ours = false;
    if (g_choice) windows::keep_shown(false);
    g_choice = nullptr;
    g_asked = {};
}

}  // namespace desktop::chooser
