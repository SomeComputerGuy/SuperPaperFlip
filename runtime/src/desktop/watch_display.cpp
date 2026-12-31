#ifdef __linux__
#include "desktop.h"
// after the others: it makes macros of words like None
#include <X11/Xlib.h>
#include <dlfcn.h>
#include <signal.h>

#include "../runtime.h"

namespace desktop {
namespace {

int display_gone(Display*) {
    LOG("[exit] the X server is gone");
    end_process(1);
}

// Xlib's own handler calls exit(), which never returns while the game's threads run.
int display_error(Display*, XErrorEvent* e) {
    LOG("[exit] the X server refused request %d.%d with error %d, resource %lx", e->request_code, e->minor_code, e->error_code, e->resourceid);
    end_process(1);
}

}  // namespace

void watch_display() {
    signal(SIGPIPE, SIG_IGN);
    void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
    if (!x11) return;
    if (const auto set = (decltype(&XSetIOErrorHandler))dlsym(x11, "XSetIOErrorHandler")) set(display_gone);
    if (const auto set = (decltype(&XSetErrorHandler))dlsym(x11, "XSetErrorHandler")) set(display_error);
}

}  // namespace desktop
#endif
