package io.github.somecomputerguy.superpaperflip;

import android.app.Notification;
import android.app.Service;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.Messenger;
import android.os.PowerManager;
import android.os.Process;
import android.os.RemoteException;
import android.os.SystemClock;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.channels.FileLock;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * Prepares the game's code, then redraws its pictures, in a process of its own: the pages and their music go on, and the process that plays the game
 * never held the compiler's memory. The app may be closed meanwhile; the next one finds the work by {@link Job} again.
 */
public final class PrepareService extends Service {
    private static final int START = 1, ASK = 2, STOP = 3;  // from the app
    private static final int STATE = 4, END = 5;            // the answers
    private static final String GAME = "game", IMAGE = "image", INFO = "info", APART = "apart", ACCEPTED = "accepted", REDRAWN = "redrawn", SINCE = "since", PID = "pid", ERROR = "error", DRAWS = "draws";

    // ---- the app's side

    /** The work as the app sees it. */
    static final class Job implements ServiceConnection {
        private static final int GONE_MS = 3000;
        private static volatile Job running;
        private static volatile int done;      // of 10000
        private static volatile int pid = -1;  // of the last one
        private static volatile boolean draws;

        private final Context context;
        private final Bundle what;
        private final Messenger answers = new Messenger(new Handler(Looper.getMainLooper(), this::answer));
        private final CompletableFuture<String> end = new CompletableFuture<>();
        private final CountDownLatch gone = new CountDownLatch(1);
        private volatile Messenger service;

        private Job(Context context, Bundle what) {
            this.context = context;
            this.what = what;
        }

        /** `image`: the opened copy, if that is another file than `game`; `accepted`: a changed program that the player wants; `info`: for a crash log. */
        static Bundle of(Uri game, String image, String accepted, String info, boolean redrawn, boolean apart) {
            Bundle b = new Bundle();
            b.putString(ACCEPTED, accepted);
            b.putParcelable(GAME, game);
            b.putString(IMAGE, image);
            b.putString(INFO, info);
            b.putBoolean(REDRAWN, redrawn);
            b.putBoolean(APART, apart);
            return b;
        }

        /** Returns when it has ended and its process is gone: null, "" if it was stopped, or an error. */
        static String run(Context c, Bundle what) throws Exception {
            Job j = new Job(c, what);
            done = 0;
            draws = false;
            running = j;
            try {
                if (!c.bindService(new Intent(c, PrepareService.class), j, BIND_AUTO_CREATE | BIND_IMPORTANT)) j.end.complete("why_ended");
                String err = j.end.get();
                c.unbindService(j);
                if (j.service != null) j.gone.await(GONE_MS, TimeUnit.MILLISECONDS);
                return err;
            } finally {
                running = null;
            }
        }

        /** How far it is; asks for the next answer. */
        static int done() {
            Job j = running;
            if (j != null) j.send(ASK, null);
            return done;
        }

        /** Whether a service works that an app before this one started. */
        static boolean goesOn(Context c) {
            try (FileOutputStream f = new FileOutputStream(mark(c)); FileLock l = f.getChannel().tryLock()) {
                return l == null;
            } catch (IOException e) {
                Log.w("superpaperflip", "preparing: the mark", e);
                return false;
            }
        }

        /** It is at the pictures, or ended there: the game could start. */
        static boolean draws() { return draws; }

        static void stop() {
            Job j = running;
            if (j != null) j.send(STOP, null);
        }

        static int pid() { return pid; }

        /** The game's code is to be prepared, but the service does not know it yet. */
        static boolean begins() {
            Job j = running;
            return WorkService.Work.running() == WorkService.Work.COMPILE && (j == null || j.service == null);
        }

        static void showAgain() {
            Job j = running;
            if (j != null && j.service != null) WorkService.Work.show(j.context, PrepareService.class);
        }

        private void send(int message, Bundle data) {
            Messenger to = service;
            if (to != null) PrepareService.send(to, message, 0, 0, data, answers);
        }

        private boolean answer(Message m) {
            Bundle b = m.getData();
            if (m.what == STATE) {
                done = m.arg1;
                pid = b.getInt(PID);
                draws = b.getBoolean(DRAWS);
                WorkService.Work.goesOn(b.getLong(SINCE), m.arg2 != 0);
            } else if (m.what == END) {
                draws = b.getBoolean(DRAWS);
                end.complete(b.getString(ERROR));
            }
            return true;
        }

        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            if (end.isDone()) return;  // it died, and the system started it anew before run() let it go
            try {
                binder.linkToDeath(gone::countDown, 0);
            } catch (RemoteException e) {
                gone.countDown();
            }
            service = new Messenger(binder);
            send(START, what);
            if (WorkService.Work.stopping()) send(STOP, null);
            WorkService.Work.show(context, PrepareService.class);
        }

        @Override
        public void onServiceDisconnected(ComponentName name) { end.complete("why_ended"); }

        @Override
        public void onBindingDied(ComponentName name) { end.complete("why_ended"); }
    }

    private static void send(Messenger to, int message, int first, int second, Bundle data, Messenger answers) {
        Message m = Message.obtain(null, message, first, second);
        if (data != null) m.setData(data);
        m.replyTo = answers;
        try {
            to.send(m);
        } catch (RemoteException e) {
            Log.w("superpaperflip", "preparing: the other side is gone");
        }
    }

    // ---- the service's side, all on its main thread but work()

    private static final int EVERY_MS = 1000, AWAKE_MS = 10 * 60_000;

    private final Handler handler = new Handler(Looper.getMainLooper(), this::asked);
    private final Messenger messenger = new Messenger(handler);
    private final Runnable update = this::update;
    private Messenger app;
    private boolean works, noted;  // noted: with a notification
    private boolean bound;         // the app is there; without work the service waits for it
    private int started;           // the last start
    private long since;
    private PowerManager.WakeLock awake;  // the display may go off; as long as the work gets on
    private int before;
    private volatile boolean loaded, stopping;

    private static int there;  // services in this process: a new one may come while the last one goes

    @Override
    public void onCreate() {
        super.onCreate();
        there++;
    }

    @Override
    public IBinder onBind(Intent intent) {
        bound = true;
        return messenger.getBinder();
    }

    @Override
    public void onRebind(Intent intent) { bound = true; }

    @Override
    public boolean onUnbind(Intent intent) {
        bound = false;
        if (!works) leave();
        return true;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        started = startId;
        WorkService.show(this, notification());
        noted = true;
        if (!works && !bound) leave();
        return START_NOT_STICKY;
    }

    private boolean asked(Message m) {
        app = m.replyTo;
        if (m.what == START && !works) begin(m.getData());
        if (m.what == STOP) {
            stopping = true;
            if (loaded) {
                Native.stopOpening(true);
                Native.cancelPreparing();
            }
        }
        Bundle b = new Bundle();
        b.putLong(SINCE, since);
        b.putInt(PID, Process.myPid());
        b.putBoolean(DRAWS, draws());
        send(app, STATE, done(), stopping ? 1 : 0, b, null);
        return true;
    }

    private void begin(Bundle what) {
        works = true;
        stopping = false;
        if (loaded) Native.stopOpening(false);
        since = SystemClock.elapsedRealtime();
        before = 0;
        awake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "superpaperflip:prepare");
        awake.setReferenceCounted(false);
        awake.acquire(AWAKE_MS);
        handler.removeCallbacks(update);
        handler.postDelayed(update, EVERY_MS);
        new Thread(() -> {
            String err;
            try {
                err = work(what);
            } catch (RuntimeException e) {
                Log.e("superpaperflip", "the preparation", e);
                err = "why_ended";
            }
            final String result = err;
            handler.post(() -> ended(result));
        }, "compile").start();
    }

    /** Locked while the service works; the system unlocks it when the process ends in any way. */
    private static File mark(Context c) { return new File(c.getNoBackupFilesDir(), "preparing"); }

    private String work(Bundle what) {
        try (FileOutputStream f = new FileOutputStream(mark(this)); FileLock l = f.getChannel().lock()) {
            return prepare(what);
        } catch (IOException e) {
            Log.e("superpaperflip", "the preparation", e);
            return "why_not_written";
        }
    }

    private String prepare(Bundle what) {
        if (!loaded) MainActivity.loadLibrary(this, what.getBoolean(APART));
        Native.setCrashInfo("app", what.getString(INFO));
        loaded = true;
        if (stopping) Native.stopOpening(true);
        Native.setOption("redrawn", what.getBoolean(REDRAWN) ? 1 : 0);
        Native.acceptGame(what.getString(ACCEPTED));
        String image = what.getString(IMAGE);
        if (image == null ? MainActivity.openGame(this, what.getParcelable(GAME), "") != null : Native.openGame(image, "") != null) return stopping ? "" : "why_unread";
        return stopping ? "" : Native.prepare();
    }

    private void ended(String err) {
        boolean drew = draws();
        works = false;
        awake.release();
        leave();
        Bundle b = new Bundle();
        b.putString(ERROR, err);
        b.putBoolean(DRAWS, drew);
        send(app, END, 0, 0, b, null);
    }

    private void leave() {
        stopForeground(STOP_FOREGROUND_REMOVE);
        noted = false;
        stopSelf(started);  // not if another start is on its way: that one has to be answered in the foreground
    }

    private int done() { return works && loaded ? Native.prepared() : 0; }
    private boolean draws() { return works && loaded && Native.drawsPictures(); }

    private void update() {
        if (!works) return;
        if (done() != before) awake.acquire(AWAKE_MS);
        before = done();
        if (noted) WorkService.update(this, notification());
        handler.postDelayed(update, EVERY_MS);
    }

    private Notification notification() {
        if (!works) return WorkService.opening(this);
        int done = done();
        return WorkService.notification(this, draws() ? R.string.work_pictures : R.string.work_compiling, WorkService.detail(this, done, draws(), (SystemClock.elapsedRealtime() - since) / 1000), done);
    }

    @Override
    public void onDestroy() {
        handler.removeCallbacksAndMessages(null);
        super.onDestroy();
        there--;
        handler.post(() -> { if (there == 0) System.exit(0); });  // its memory is the game's now
    }
}
