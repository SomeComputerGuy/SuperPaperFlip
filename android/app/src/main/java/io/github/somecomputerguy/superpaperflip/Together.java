package io.github.somecomputerguy.superpaperflip;

import java.util.ArrayDeque;

final class Together {
    enum Now { PASSES, WAITS, BOTH, ENDS }

    static final long WITHIN = 80;

    private record Waiting(long at, boolean down) {}

    private final ArrayDeque<Waiting> waiting = new ArrayDeque<>();
    private long since;
    private boolean other, dropped;

    Now late(boolean down, long now) {
        if (!down && dropped) {
            dropped = false;
            return Now.ENDS;
        }
        if (down && other && now - since <= WITHIN) {
            dropped = true;
            other = false;
            return Now.BOTH;
        }
        waiting.add(new Waiting(now + WITHIN, down));
        return Now.WAITS;
    }

    Now other(boolean down, long now) {
        other = down;
        if (!down) return Now.PASSES;
        since = now;
        if (waiting.isEmpty() || !waiting.peekLast().down || now > waiting.peekLast().at) return Now.PASSES;
        waiting.pollLast();
        dropped = true;
        other = false;
        return Now.BOTH;
    }

    Boolean next(long now) { return waiting.isEmpty() || now < waiting.peek().at ? null : (Boolean) waiting.poll().down; }
}
