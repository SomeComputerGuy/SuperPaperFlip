package io.github.somecomputerguy.superpaperflip;

/** A hint that is shown once: until it has been seen, or the player has done what it says. What covers it takes it away for now.
 *  desktop::OnceHint on computers. */
final class OnceHint {
    final long lasts;
    private long since;
    private boolean shown, seen;

    OnceHint(long lasts) { this.lasts = lasts; }

    /** Is it to be shown now? `free`: it has its place on the screen and the player's attention. `now` in the unit of `lasts`. */
    boolean look(boolean free, long now) {
        if (seen || !free) return shown = false;
        if (!shown) since = now;
        shown = true;
        if (now - since < lasts) return true;
        done();
        return false;
    }

    void done() {
        seen = true;
        shown = false;
    }

    boolean shown() { return shown; }

    boolean seen() { return seen; }
}
