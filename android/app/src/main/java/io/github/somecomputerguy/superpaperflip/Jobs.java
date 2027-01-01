package io.github.somecomputerguy.superpaperflip;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.function.BiConsumer;
import java.util.function.Consumer;

/**
 * Work with files apart from the app's main thread: they may lie on a drive that sleeps, or on one that never answers. Each job has a thread
 * of its own, so one that hangs holds up no other. What came of it goes to the page (`A`, the activity) that is there by then, once; while
 * there is none, it waits for the next one. All but the work itself happens on the main thread.
 */
final class Jobs<A> {
    /** what the player sees of a job that takes longer */
    interface Window { void close(); }

    private static final long ANSWER_MS = 500;  // who pressed something and sees nothing for longer presses again

    interface Host<A> {
        void onMain(Runnable r, long afterMs);
        void onOwnThread(Runnable r);
        /** `cancel`: null when it must be finished */
        Window show(A page, int message, Runnable cancel);
        void failed(Exception e);
        /** an answer was given, and nothing else is worked at */
        void idle(A page);
    }

    private static final class Job<A, T> {
        int message;
        BiConsumer<A, T> done;
        Consumer<A> givenUp;
        T got;
        boolean silent, slow, over;
        Window window;

        void end(A page) { done.accept(page, got); }
    }

    private final Host<A> host;
    private final List<Job<A, ?>> all = new ArrayList<>();
    private A here;

    Jobs(Host<A> host) { this.host = host; }

    /**
     * `done` gets what `work` returned, or null when it failed. After `slowMs` a window with `message` says what goes on; 0: none does.
     * `givenUp`: for reading only. The player can cancel it then: this is called in place of `done`, and what is still read is dropped.
     */
    <T> void start(int message, long slowMs, Callable<T> work, BiConsumer<A, T> done, Consumer<A> givenUp) {
        final Job<A, T> job = new Job<>();
        job.message = message;
        job.done = done;
        job.givenUp = givenUp;
        job.silent = message == 0 || slowMs > ANSWER_MS;
        all.add(job);
        host.onOwnThread(() -> {
            T got = null;
            try {
                got = work.call();
            } catch (Exception e) {
                host.failed(e);
            }
            final T result = got;
            host.onMain(() -> {
                job.got = result;
                job.over = true;
                answer();
            }, 0);
        });
        if (message != 0) host.onMain(() -> {
            job.slow = true;
            look();
        }, slowMs);
    }

    /** `page` is there from now on, in place of the one before. */
    void here(A page) {
        if (here != page) gone(here);
        here = page;
        look();
        answer();
    }

    void gone(A page) {
        if (page == null || here != page) return;
        here = null;
        for (Job<A, ?> j : all) close(j);
    }

    /** One has begun of which nothing is seen yet: what is pressed now was not meant for what comes of it. */
    boolean begins() { return all.stream().anyMatch(j -> !j.silent && !j.slow && !j.over); }

    /** something that must be finished */
    boolean changing() { return all.stream().anyMatch(j -> j.message != 0 && j.givenUp == null && !j.over); }

    boolean working() { return !all.isEmpty(); }

    private void look() {
        for (Job<A, ?> j : all)
            if (here != null && j.slow && !j.over && j.window == null) j.window = host.show(here, j.message, j.givenUp == null ? null : () -> giveUp(j));
    }

    private void giveUp(Job<A, ?> job) {
        if (here == null || job.over || !all.remove(job)) return;
        close(job);
        job.givenUp.accept(here);
    }

    private void answer() {
        while (here != null) {
            final Job<A, ?> job = all.stream().filter(j -> j.over).findFirst().orElse(null);
            if (job == null) return;
            all.remove(job);
            close(job);
            job.end(here);
            if (here != null && all.isEmpty()) host.idle(here);
        }
    }

    private static void close(Job<?, ?> job) {
        final Window w = job.window;
        job.window = null;
        if (w != null) w.close();
    }
}
