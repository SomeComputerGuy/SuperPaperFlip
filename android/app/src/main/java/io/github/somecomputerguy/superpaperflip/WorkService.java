package io.github.somecomputerguy.superpaperflip;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;

import java.util.concurrent.Callable;

/**
 * Keeps the app running while the game's code is prepared (several minutes): a foreground service with a progress
 * notification, so the work continues when the app is in the background. The work itself runs on a thread of
 * {@link Work}; the service only shows it.
 */
public final class WorkService extends Service {
    private static final String CHANNEL = "work";
    private static final int ID = 1;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable update = this::update;

    /** The one long job that may run, shared by every MainActivity instance. */
    static final class Work {
        static final int OPEN = 1, COMPILE = 2;
        private static final int SHOW_MS = 2000;     // opening mostly takes less: no notification then
        private static int running;                  // OPEN, COMPILE or 0
        private static long startedAt;               // SystemClock.elapsedRealtime()
        private static volatile boolean cancelled;
        private static int finished;                 // a finished job not yet shown by an activity
        private static String finishedErr;
        private static boolean finishedCancelled;

        static synchronized int running() { return running; }

        static long elapsedSeconds() { return (SystemClock.elapsedRealtime() - startedAt) / 1000; }

        static synchronized boolean waits() { return finished != 0; }

        static void markCancelled() { cancelled = true; }

        static boolean stopping() { return cancelled; }

        /** Starts `job` (returns null or an error) unless a job is running; the result goes to MainActivity.workFinished. */
        static synchronized boolean start(Context ctx, int kind, Callable<String> job) {
            if (running != 0) return false;
            running = kind;
            cancelled = false;
            finished = 0;
            startedAt = SystemClock.elapsedRealtime();
            Context app = ctx.getApplicationContext();
            if (kind == COMPILE) show(app);
            else new Handler(Looper.getMainLooper()).postDelayed(() -> { if (running() == kind) show(app); }, SHOW_MS);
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
            }, kind == OPEN ? "open" : "compile").start();
            return true;
        }

        private static void show(Context app) {
            try {
                app.startForegroundService(new Intent(app, WorkService.class));
            } catch (RuntimeException e) {  // e.g. not allowed from the background: the work still runs
                Log.w("superpaperflip", "work notification", e);
            }
        }

        /** Shows a finished job's result in `a` (once); false if there is none. */
        static boolean takeFinished(MainActivity a) {
            int kind;
            String err;
            boolean wasCancelled;
            synchronized (Work.class) {
                if (finished == 0) return false;
                kind = finished;
                err = finishedErr;
                wasCancelled = finishedCancelled;
                finished = 0;
            }
            a.workFinished(kind, err, wasCancelled);
            return true;
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        NotificationManager nm = getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, getString(R.string.work_channel), NotificationManager.IMPORTANCE_LOW));
        if (Build.VERSION.SDK_INT >= 34) startForeground(ID, build(), ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        else startForeground(ID, build());
        handler.removeCallbacks(update);
        handler.postDelayed(update, 1000);
        return START_NOT_STICKY;
    }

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
        if (Work.running() == 0) {
            stopForeground(STOP_FOREGROUND_REMOVE);
            stopSelf();
            MainActivity a = MainActivity.instance;
            if (taskRemoved && Work.finished == 0 && (a == null || a == removedActivity)) Process.killProcess(Process.myPid());
            taskRemoved = false;
            removedActivity = null;
            return;
        }
        getSystemService(NotificationManager.class).notify(ID, build());
        handler.postDelayed(update, 1000);
    }

    static int percent(int done) { return Math.min(99, done / 100); }

    private Notification build() {
        boolean compile = Work.running() == Work.COMPILE;
        int done = compile ? Native.prepared() : 0;
        long s = Work.elapsedSeconds();
        String text = !compile ? "" : done > 0 ? getString(R.string.work_detail, percent(done), s / 60, s % 60) : getString(R.string.compile_detail_split, s / 60, s % 60);
        Intent open = new Intent(this, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        PendingIntent pi = PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        return new Notification.Builder(this, CHANNEL)
                .setSmallIcon(R.drawable.ic_notification)
                .setContentTitle(getString(compile ? R.string.work_compiling : R.string.check_running))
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
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) { return null; }
}
