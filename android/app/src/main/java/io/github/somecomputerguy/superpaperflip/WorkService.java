package io.github.somecomputerguy.superpaperflip;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;

import java.util.concurrent.Callable;

/**
 * Keeps the app running while the player's copy is opened, which takes minutes if it is packed: a foreground service with
 * a notification, so the work continues when the app is in the background. The work itself runs on a thread of
 * {@link Work}; the service only shows it. The game's code is prepared by {@link PrepareService}, which is in the foreground
 * from here on as well: Android 12 and newer would refuse it once the copy is open, if the app is in the background by then.
 */
public final class WorkService extends Service {
    private static final String CHANNEL = "work";
    private static final int ID = 1;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable update = this::update;
    private static final int AWAKE_MS = 10 * 60_000;
    private PowerManager.WakeLock awake;  // the display may go off; as long as the work gets on
    private long before = -1;

    /** The one long job that may run, shared by every MainActivity instance. */
    static final class Work {
        static final int OPEN = 1, COMPILE = 2, UPDATE = 3, COPY = 4;
        private static final int SHOW_MS = 2000;     // opening mostly takes less: no notification then
        private static int running;                  // one of them, or 0
        private static int last;                     // the kind of the newest job
        private static volatile long startedAt;               // SystemClock.elapsedRealtime()
        private static volatile boolean cancelled;
        private static int finished;                 // a finished job not yet shown by an activity
        private static String finishedErr;
        private static boolean finishedCancelled;

        static synchronized int running() { return running; }

        static long elapsedSeconds() { return (SystemClock.elapsedRealtime() - startedAt) / 1000; }

        static synchronized boolean waits() { return finished != 0; }

        static void markCancelled() { cancelled = true; }

        static boolean stopping() { return cancelled; }

        /** An app before this one began it, and may have stopped it. */
        static void goesOn(long since, boolean stopping) {
            startedAt = since;
            cancelled |= stopping;
        }

        /** Starts `job` (returns null or an error) unless a job is running; the result goes to MainActivity.workFinished. */
        static synchronized boolean start(Context ctx, int kind, Callable<String> job) {
            if (running != 0) return false;
            running = last = kind;
            cancelled = false;
            finished = 0;
            startedAt = SystemClock.elapsedRealtime();
            Context app = ctx.getApplicationContext();
            if (kind == OPEN || kind == COPY) new Handler(Looper.getMainLooper()).postDelayed(() -> { if (running() == kind) show(app, WorkService.class); }, SHOW_MS);
            else if (kind == UPDATE) show(app, WorkService.class);
            new Thread(() -> {
                String err;
                try {
                    err = job.call();
                } catch (Exception e) {
                    err = String.valueOf(e);
                }
                final String result = err;
                new Handler(Looper.getMainLooper()).post(() -> {
                    synchronized (Work.class) {
                        finished = running;
                        finishedErr = result;
                        finishedCancelled = cancelled;
                        running = 0;
                    }
                    MainActivity a = MainActivity.instance;
                    if (a != null && !a.isDestroyed()) takeFinished(a);
                });
            }, kind == OPEN ? "open" : kind == UPDATE ? "update" : kind == COPY ? "copy" : "compile").start();
            return true;
        }

        static boolean takesLong() { return SystemClock.elapsedRealtime() - startedAt >= SHOW_MS; }

        private static boolean opensLong() { return (running() == OPEN || running() == COPY) && takesLong(); }

        /** The app is in front: what Android may have refused in the background is asked for again. */
        static void showAgain(Context app) {
            if (opensLong() || running() == UPDATE) show(app, WorkService.class);
            PrepareService.Job.showAgain();
        }

        /** Puts `service` in the foreground. */
        static void show(Context app, Class<? extends Service> service) {
            try {
                app.startForegroundService(new Intent(app, service));
            } catch (RuntimeException e) {  // not allowed from the background: the work still runs, see showAgain()
                Log.w("superpaperflip", "work notification", e);
            }
        }

        /** Shows a finished job's result in `a` (once); false if there is none. */
        static boolean takeFinished(MainActivity a) {
            int kind;
            String err;
            boolean wasCancelled;
            synchronized (Work.class) {
                if (finished == 0 || finished == UPDATE && !a.inFront()) return false;
                kind = finished;
                err = finishedErr;
                wasCancelled = finishedCancelled;
                finished = 0;
            }
            a.workFinished(kind, err, wasCancelled);
            return true;
        }
    }

    /** The app is left while a save state is still being written. */
    static void keepForStates(Context c) {
        forStates = true;
        Work.show(c.getApplicationContext(), WorkService.class);
    }

    private static boolean forStates;

    private static final long WRITE_WAIT_MS = 60000;
    private static boolean ends;

    static boolean gameEnds() { return ends; }

    /**
     * The game is left for good. What is being written is finished first: a state needs the running game for that, and the game its own
     * save. Then the process ends, as the game cannot start twice in one. An app that was opened meanwhile starts again in a new one.
     */
    static void endGame() {
        if (ends) return;
        ends = true;
        new Thread(() -> {
            for (final long until = SystemClock.elapsedRealtime() + WRITE_WAIT_MS; Native.statesWorking() && SystemClock.elapsedRealtime() < until; ) SystemClock.sleep(50);
            Native.stop();
            new Handler(Looper.getMainLooper()).post(() -> {
                final MainActivity a = MainActivity.instance;
                if (a != null && !a.gameStarted() && !a.isFinishing()) a.restartFresh();
                else Native.endProcess();
            });
        }, "end").start();
    }

    private static boolean opens() { return Work.running() == Work.OPEN || PrepareService.Job.begins(); }

    /** Both services have the same notification: it stays until the last one leaves the foreground. */
    static void show(Service s, Notification n) {
        NotificationManager nm = s.getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, s.getString(R.string.work_channel), NotificationManager.IMPORTANCE_LOW));
        if (Build.VERSION.SDK_INT >= 34) s.startForeground(ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        else s.startForeground(ID, n);
    }

    @Override
    public void onCreate() {
        super.onCreate();
        awake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "superpaperflip:work");
        awake.setReferenceCounted(false);
        awake.acquire(AWAKE_MS);
    }

    /** What is done of the work that runs, in its own measure. */
    private static long done() {
        switch (Work.running()) {
            case Work.OPEN: return Native.unpacked()[0];
            case Work.COPY: return Native.folderProgress()[0];
            case Work.UPDATE: return Updater.progress()[0];
            default: return 0;
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        started = startId;
        if (forStates && !opens()) show(this, notification(this, R.string.quit_saving, "", 0));
        else if (Work.last == Work.UPDATE) show(this, updating());
        else if (Work.last == Work.COPY) show(this, copying());
        else {
            show(this, opening(this));
            if (!bound) bound = bindService(new Intent(this, PrepareService.class), prepare, BIND_AUTO_CREATE);
            Work.show(this, PrepareService.class);
        }
        handler.removeCallbacks(update);
        handler.postDelayed(update, 1000);
        return START_NOT_STICKY;
    }

    /** As long as there is one, PrepareService waits for its work. */
    private final ServiceConnection prepare = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName name, IBinder binder) {}
        @Override public void onServiceDisconnected(ComponentName name) {}
    };
    private boolean bound;
    private int started;

    private static boolean taskRemoved;
    private static MainActivity removedActivity;

    @Override
    public void onTaskRemoved(Intent rootIntent) {
        taskRemoved = true;
        removedActivity = MainActivity.instance;
        handler.removeCallbacks(update);
        update();
    }

    private void update() {
        forStates = forStates && (ends || Native.statesWorking());
        final boolean loads = Work.running() == Work.UPDATE, copies = Work.running() == Work.COPY;
        if (!opens() && !forStates && !loads && !copies) {
            stopForeground(STOP_FOREGROUND_REMOVE);
            stopSelf(started);
            MainActivity a = MainActivity.instance;
            if (taskRemoved && Work.running() == 0 && Work.finished == 0 && (a == null || a == removedActivity)) {
                if (ends || a != null && a.gameStarted()) endGame();
                else Process.killProcess(Process.myPid());
            }
            taskRemoved = false;
            removedActivity = null;
            return;
        }
        final long done = done();
        if (done != before) awake.acquire(AWAKE_MS);
        before = done;
        if (Work.running() == Work.OPEN) update(this, opening(this));
        if (loads) update(this, updating());
        if (copies) update(this, copying());
        handler.postDelayed(update, 1000);
    }

    static void update(Service s, Notification n) { s.getSystemService(NotificationManager.class).notify(ID, n); }

    static Notification opening(Context c) {
        final int done = Work.running() == Work.OPEN ? unpacked() : 0;
        return notification(c, R.string.check_running, done > 0 ? percent(done) + "%" : "", done);
    }

    private Notification updating() {
        long[] p = Updater.progress();
        int done = p[1] > 0 ? (int) (p[0] * 10000 / p[1]) : 0;
        long s = Work.elapsedSeconds();
        return notification(this, R.string.update_loading, done > 0 ? getString(R.string.work_detail, percent(done), s / 60, s % 60) : "", done);
    }

    private Notification copying() {
        final int done = copied();
        final long s = Work.elapsedSeconds();
        return notification(this, R.string.folder_copying, done > 0 ? getString(R.string.work_detail, percent(done), s / 60, s % 60) : "", done);
    }

    static int copied() { return of10000(Native.folderProgress()); }

    static int unpacked() { return of10000(Native.unpacked()); }

    static int of10000(long[] p) { return p[1] > 0 ? (int) Math.min(10000, p[0] * 10000 / p[1]) : 0; }

    static int percent(int done) { return Math.min(99, done / 100); }

    static String detail(Context c, int done, boolean pictures, long s) {
        return done > 0 || pictures ? c.getString(R.string.work_detail, percent(done), s / 60, s % 60) : c.getString(R.string.compile_detail_split, s / 60, s % 60);
    }

    static Notification notification(Context c, int title, String text, int done) {
        Intent open = new Intent(c, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        PendingIntent pi = PendingIntent.getActivity(c, 0, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        return new Notification.Builder(c, CHANNEL)
                .setSmallIcon(R.drawable.ic_notification)
                .setContentTitle(c.getString(title))
                .setContentText(text)
                .setProgress(10000, done, done == 0)
                .setOngoing(true)
                .setOnlyAlertOnce(true)
                .setContentIntent(pi)
                .build();
    }

    @Override
    public void onDestroy() {
        handler.removeCallbacks(update);
        if (bound) unbindService(prepare);
        awake.release();
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) { return null; }
}
