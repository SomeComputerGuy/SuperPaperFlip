package io.github.somecomputerguy.superpaperflip;

import android.app.Activity;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Build;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.function.Consumer;

final class CrashLogs {
    private static final int KEEP = 10;
    private static final int RUN_LINES = 100_000;
    private static final String ACTION_SHARED = BuildConfig.APPLICATION_ID + ".CRASH_LOGS_SHARED";

    private CrashLogs() {}

    /** the app's folder a computer can reach: crash logs, saves and copied files */
    static File work(Context c) {
        File f = c.getExternalFilesDir(null);
        return f != null ? f : c.getFilesDir();
    }

    static File dir(Context c) { return new File(work(c), "captures"); }

    static boolean isLogName(String n) { return n.matches("superpaperflip_[0-9A-Za-z.-]+_\\d{8}-\\d{6}\\.log"); }

    // About > Share game log's zip (only the newest is kept)
    static boolean isGameLogName(String n) { return n.matches("superpaperflip_game_[0-9A-Za-z.-]+_\\d{8}-\\d{6}\\.zip"); }

    static String appVersion(Context c) {
        try {
            return c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName;
        } catch (Exception e) {
            return "";
        }
    }

    private static java.util.Set<String> shared(SharedPreferences prefs) {
        return new java.util.HashSet<>(prefs.getStringSet("crash_shared", java.util.Collections.emptySet()));
    }

    /** At start: deletes the logs shared in an earlier run. */
    static void deleteShared(Context c, SharedPreferences prefs) {
        java.util.Set<String> names = shared(prefs);
        if (names.isEmpty()) return;
        File d = dir(c);
        for (String n : names)
            if (isLogName(n)) new File(d, n).delete();
        prefs.edit().remove("crash_shared").apply();
    }

    /** the logs not shared yet, newest first */
    static List<File> list(Context c, SharedPreferences prefs) {
        java.util.Set<String> gone = shared(prefs);
        File[] fs = dir(c).listFiles((d, n) -> isLogName(n) && !gone.contains(n));
        if (fs == null) return new ArrayList<>();
        Arrays.sort(fs, (x, y) -> Long.compare(y.lastModified(), x.lastModified()));
        List<File> out = new ArrayList<>(Arrays.asList(fs));
        while (out.size() > KEEP) out.remove(out.size() - 1).delete();
        return out;
    }

    static boolean offerNew(MainActivity a, boolean inFront) {
        final SharedPreferences prefs = a.prefs;
        List<File> logs = list(a, prefs);
        if (logs.isEmpty()) return false;
        File newest = logs.get(0);
        if (!inFront && newest.lastModified() <= prefs.getLong("crash_seen_ms", 0)) return false;
        prefs.edit().putLong("crash_seen_ms", newest.lastModified()).apply();
        a.ask(now -> showOffer(now, newest));
        return true;
    }

    private static void showOffer(MainActivity a, File log) {
        final SharedPreferences prefs = a.prefs;
        boolean tv = MainActivity.isTv(a);
        Consumer<MainActivity> again = now -> now.ask(x -> showOffer(x, log));
        GameDialog d = new GameDialog(a).title(R.string.crash_title).message(a.getString(tv ? R.string.crash_info : R.string.crash_text_report) + "\n\n" + a.getString(R.string.crash_reset_text)).cancelable(false).centred();
        if (!tv) d.info(() -> details(a, R.string.crash_info));
        d.button(R.string.crash_start_game, a::answered).primary().button(R.string.crash_safe_mode, a::startSafe).button(R.string.crash_reset, a::startWithPictureReset)
                .button(R.string.opt_check_game, () -> GameCheck.ask(a, () -> again.accept(a)))
                .button(tv ? R.string.crash_save : R.string.crash_share, () -> share(a, prefs, List.of(log), MainActivity::answered, again));
        if (!tv) d.button(R.string.crash_github, () -> reportOnGitHub(a, prefs, () -> read(log), false, () -> again.accept(a), a::answered));
        d.button(R.string.opt_quit, a::quitApp).destructive().show();
    }

    private static void details(Activity a, int text) {
        new GameDialog(a).title(R.string.setup_details).message(text).button(R.string.opt_ok, null).show();
    }

    private static String read(File log) {
        try {
            return new String(java.nio.file.Files.readAllBytes(log.toPath()), java.nio.charset.StandardCharsets.UTF_8);
        } catch (java.io.IOException e) {
            return "";
        }
    }

    private static void reportOnGitHub(Activity a, SharedPreferences prefs, java.util.function.Supplier<String> log, boolean gameLog, Runnable back,
            Runnable then) {
        String hint = a.getString(gameLog ? R.string.game_log_github_paste : R.string.crash_github_paste);
        String graphics = graphics();
        GameDialog busy = new GameDialog(a).message(R.string.crash_github_collecting).cancelable(false);
        busy.show();
        new Thread(() -> {
            CrashReport r = CrashReport.build(log.get(), logcat("--pid=" + android.os.Process.myPid(), RUN_LINES), hint, graphics);
            a.runOnUiThread(() -> {
                if (!a.isDestroyed()) busy.dismiss();
                if (a.isFinishing() || a.isDestroyed()) return;
                android.text.SpannableStringBuilder f = new android.text.SpannableStringBuilder();
                for (int i = 0; i < CrashReport.NAMES.length; i++) {
                    if (i > 0) f.append('\n');
                    int at = f.length();
                    f.append(CrashReport.NAMES[i]).append(": ");
                    f.setSpan(new android.text.style.StyleSpan(android.graphics.Typeface.BOLD), at, f.length(), 0);
                    f.append(r.facts[i]);
                }
                android.widget.TextView facts = new android.widget.TextView(a);
                facts.setTextSize(15);
                facts.setTextColor(GameUi.INK);
                facts.setText(f);
                android.widget.TextView full = new android.widget.TextView(a) {
                    @Override
                    protected void onMeasure(int w, int h) {
                        if (MeasureSpec.getMode(w) == MeasureSpec.UNSPECIFIED) setMeasuredDimension(0, 0);
                        else super.onMeasure(w, h);
                    }
                };
                full.setTextSize(11);
                full.setTypeface(android.graphics.Typeface.MONOSPACE);
                full.setTextColor(GameUi.INK);
                full.setText(r.fullText);
                android.widget.LinearLayout preview = new android.widget.LinearLayout(a);
                preview.setOrientation(android.widget.LinearLayout.VERTICAL);
                preview.addView(facts);
                android.widget.LinearLayout.LayoutParams flp = new android.widget.LinearLayout.LayoutParams(-1, -2);
                flp.topMargin = GameUi.px(a, 12);
                preview.addView(full, flp);
                new GameDialog(a).title(R.string.crash_github).message(R.string.crash_github_text).content(preview).cancelable(false).centred()
                        .info(() -> details(a, gameLog ? R.string.game_log_github_info : R.string.crash_github_info))
                        .button(R.string.opt_cancel, back).destructive()
                        .button(R.string.crash_github_send, () -> {
                            android.content.ClipboardManager cm = (android.content.ClipboardManager) a.getSystemService(Context.CLIPBOARD_SERVICE);
                            if (cm != null) cm.setPrimaryClip(ClipData.newPlainText(a.getString(gameLog ? R.string.game_log_subject : R.string.crash_subject), r.paste));
                            try {
                                a.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(r.url)));
                            } catch (android.content.ActivityNotFoundException e) {
                                android.widget.Toast.makeText(a, R.string.crash_github_no_browser, android.widget.Toast.LENGTH_LONG).show();
                            }
                            then.run();
                        })
                        .show();
            });
        }, "crash-report").start();
    }

    /**
     * At start: if Android recorded that the last run ended unexpectedly while the game was in the
     * foreground (a crash our crash handler can't catch, such as one in the GPU driver's process,
     * running out of memory, or a watchdog), writes a log of it in the crash logs' place: the exit
     * reason with Android's description, the memory the app used, Android's trace for a hang, the
     * end of the previous run's log and the device context. Android 11 and newer.
     */
    static boolean recordExit(Activity a, SharedPreferences prefs, boolean marked) {
        boolean inFront = marked;
        try {
            List<android.app.ApplicationExitInfo> exits = exits(a);
            long seen = prefs.getLong("exit_seen_ms", 0);
            android.app.ApplicationExitInfo e = null;
            long newest = seen;
            for (android.app.ApplicationExitInfo x : exits) {
                newest = Math.max(newest, x.getTimestamp());
                if (x.getTimestamp() > seen && isGame(a, x) && (e == null || x.getTimestamp() > e.getTimestamp())) e = x;
            }
            if (newest > seen) prefs.edit().putLong("exit_seen_ms", newest).apply();
            if (e != null && restarted(e, exits)) return false;
            inFront = ExitVerdict.endedInFront(marked, e == null ? 0 : e.getReason(), e == null ? 0 : e.getImportance());
            if (!inFront && (e == null || !unexpected(a, e))) return false;
            if (e == null) {
                List<File> logs = list(a, prefs);
                if (logs.isEmpty() || logs.get(0).lastModified() <= prefs.getLong("crash_seen_ms", 0)) writeExitLog(a, prefs, null);
                return inFront;
            }
            // our crash handler wrote a log for this one already: the run's log lines go into it (the
            // handler can't read them; they show e.g. the GPU driver's own messages before an abort)
            File[] own = dir(a).listFiles((d, n) -> isLogName(n));
            if (own != null)
                for (File f : own)
                    if (Math.abs(f.lastModified() - e.getTimestamp()) < 120_000) {
                        appendRunLog(f, e);
                        return inFront;
                    }
            writeExitLog(a, prefs, e);
        } catch (RuntimeException ignored) {
            // no exit record (some vendors): nothing to report
        }
        return inFront;
    }

    private static List<android.app.ApplicationExitInfo> exits(Activity a) {
        try {
            android.app.ActivityManager am = (android.app.ActivityManager) a.getSystemService(Context.ACTIVITY_SERVICE);
            if (am != null) return am.getHistoricalProcessExitReasons(a.getPackageName(), 0, 0);
        } catch (RuntimeException ignored) {
        }
        return new ArrayList<>();
    }

    /** Whether the game's last run ended so that its graphics driver may be the cause; when nothing is known, too. */
    static boolean lastRunDriverFailed(Activity a) {
        android.app.ApplicationExitInfo e = null;
        for (android.app.ApplicationExitInfo x : exits(a))
            if (isGame(a, x) && (e == null || x.getTimestamp() > e.getTimestamp())) e = x;
        return e == null || ExitVerdict.driverMayHaveFailed(e.getReason(), e.getStatus());
    }

    // not RestartActivity's process, and not PrepareService's
    private static boolean isGame(Activity a, android.app.ApplicationExitInfo x) { return a.getApplicationInfo().processName.equals(x.getProcessName()); }

    // RestartActivity's own process (it ends itself once the game is launched again)
    private static boolean isRestarter(android.app.ApplicationExitInfo x) {
        String n = x.getProcessName();
        return n != null && n.endsWith(":restart");
    }

    // the game's process ended by RestartActivity: SIGKILL in the foreground, with the restarter's own exit seconds later
    private static boolean restarted(android.app.ApplicationExitInfo e, List<android.app.ApplicationExitInfo> exits) {
        if (e.getReason() != android.app.ApplicationExitInfo.REASON_SIGNALED) return false;
        for (android.app.ApplicationExitInfo x : exits)
            if (isRestarter(x) && x.getTimestamp() >= e.getTimestamp() && x.getTimestamp() - e.getTimestamp() < 10_000) return true;
        return false;
    }

    static long updatedAt(Context a) {
        try {
            return a.getPackageManager().getPackageInfo(a.getPackageName(), 0).lastUpdateTime;
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
            return 0;
        }
    }

    private static boolean unexpected(Activity a, android.app.ApplicationExitInfo e) {
        boolean trace = false;
        if (Build.VERSION.SDK_INT >= 31 && e.getReason() == android.app.ApplicationExitInfo.REASON_SIGNALED) {
            try (java.io.InputStream in = e.getTraceInputStream()) {
                trace = in != null;
            } catch (java.io.IOException ignored) {
            }
        }
        return ExitVerdict.isCrash(e.getReason(), e.getStatus(), e.getImportance(), e.getTimestamp(), updatedAt(a), trace);
    }

    private static final String[] REASONS = {"unknown", "exit (self)", "signaled", "low memory", "crash (Java)", "crash (native)", "not responding (ANR)",
            "initialization failure", "permission change", "excessive resource use", "user requested", "user stopped", "dependency died", "other",
            "freezer", "package state change", "package updated"};

    private static void appendRunLog(File f, android.app.ApplicationExitInfo e) {
        String s = "\n  [log of the run]\n" + logcat("--pid=" + e.getPid(), RUN_LINES) + "  [crash buffer]\n" + logcat("-b crash", RUN_LINES)
                + tombstone(e);
        try (java.io.FileOutputStream out = new java.io.FileOutputStream(f, true)) {
            out.write(s.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (java.io.IOException ignored) {
        }
    }

    private static String tombstone(android.app.ApplicationExitInfo e) {
        if (Build.VERSION.SDK_INT < 31 || e.getReason() != android.app.ApplicationExitInfo.REASON_CRASH_NATIVE) return "";
        try (java.io.InputStream in = e.getTraceInputStream()) {
            if (in == null) return "";
            java.io.ByteArrayOutputStream b = new java.io.ByteArrayOutputStream();
            byte[] buf = new byte[65536];
            for (int k; b.size() < 16 << 20 && (k = in.read(buf)) > 0; ) b.write(buf, 0, k);
            StringBuilder s = new StringBuilder("  [tombstone]\n");
            for (String l : Tombstone.text(b.toByteArray()).split("\n")) s.append(CrashReport.scrub(l)).append('\n');
            return s.toString();
        } catch (java.io.IOException ex) {
            return "";
        }
    }

    private static String game() {
        String version = Native.gameVersion();
        return version.isEmpty() ? "" : "  [game]\n    game files: " + version + "\n";
    }

    private static void writeExitLog(Activity a, SharedPreferences prefs, android.app.ApplicationExitInfo e) {
        StringBuilder s = new StringBuilder();
        if (e == null) {
            s.append("EXIT: ended in front, no record of it\n  [app]\n    ").append(appInfo(a, prefs).replace("\n", "\n    ")).append('\n').append(game());
            s.append("  [log]\n").append(logcat("-b main", RUN_LINES));
            writeLog(a, System.currentTimeMillis(), s);
            return;
        }
        int r = e.getReason();
        s.append("EXIT: ").append(r >= 0 && r < REASONS.length ? REASONS[r] : "reason " + r).append(" (status ").append(e.getStatus()).append(")\n");
        s.append("  description: ").append(e.getDescription() != null ? CrashReport.scrub(e.getDescription()) : "-").append('\n');
        s.append("  when: ").append(new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date(e.getTimestamp())))
                .append(", importance ").append(e.getImportance()).append(", PSS ").append(e.getPss() / 1024).append(" MB, RSS ")
                .append(e.getRss() / 1024).append(" MB\n");
        s.append("  [app]\n    ").append(appInfo(a, prefs).replace("\n", "\n    ")).append('\n').append(game());
        if (r == android.app.ApplicationExitInfo.REASON_ANR) {
            s.append("  [trace]\n");
            try (java.io.InputStream in = e.getTraceInputStream()) {
                if (in != null) for (String l : text(in, 200_000).split("\n")) s.append(CrashReport.scrub(l)).append('\n');
            } catch (java.io.IOException ignored) {
            }
        }
        s.append("  [log of the previous run]\n").append(logcat("--pid=" + e.getPid(), RUN_LINES));
        s.append("  [crash buffer]\n").append(logcat("-b crash", RUN_LINES));
        s.append(tombstone(e));
        writeLog(a, e.getTimestamp(), s);
    }

    private static void writeLog(Activity a, long at, CharSequence s) {
        String when = new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", java.util.Locale.US).format(new java.util.Date(at));
        File f = new File(dir(a), "superpaperflip_" + appVersion(a) + "_" + when + ".log");
        //noinspection ResultOfMethodCallIgnored
        f.getParentFile().mkdirs();
        try (java.io.FileOutputStream out = new java.io.FileOutputStream(f)) {
            out.write(s.toString().getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (java.io.IOException ignored) {
        }
    }

    // the app's own log lines (Android lets an app read only those), the last `max`; paths cut to their last part
    private static String logcat(String filter, int max) {
        java.util.ArrayDeque<String> lines = new java.util.ArrayDeque<>();
        try {
            List<String> cmd = new ArrayList<>(Arrays.asList("logcat", "-d", "-v", "time"));
            cmd.addAll(Arrays.asList(filter.split(" ")));
            Process p = new ProcessBuilder(cmd).redirectErrorStream(true).start();
            try (java.io.BufferedReader rd = new java.io.BufferedReader(new java.io.InputStreamReader(p.getInputStream(),
                    java.nio.charset.StandardCharsets.UTF_8))) {
                for (String l; (l = rd.readLine()) != null; ) {
                    lines.add("    " + CrashReport.scrub(l));
                    if (lines.size() > max) lines.removeFirst();
                }
            } finally {
                p.destroy();
            }
        } catch (java.io.IOException ex) {
            lines.add("    logcat failed: " + ex.getMessage());
        }
        return String.join("\n", lines) + "\n";
    }

    private static void addSaves(java.util.zip.ZipOutputStream out, File dir, String at) throws java.io.IOException {
        File[] fs = dir.listFiles();
        if (fs == null) return;
        Arrays.sort(fs);
        for (File f : fs) {
            if (f.isDirectory()) {
                if (f.getName().matches("R8P[EPJK]")) addSaves(out, f, at + f.getName() + "/");
                continue;
            }
            if (!f.getName().matches("wiimario0[0-3]|banner\\.bin")) continue;
            byte[] b = java.nio.file.Files.readAllBytes(f.toPath());
            out.putNextEntry(new java.util.zip.ZipEntry(at + f.getName()));
            out.write(b);
            out.closeEntry();
        }
    }

    private static String text(java.io.InputStream in, int max) throws java.io.IOException {
        byte[] b = new byte[max];
        int n = 0;
        for (int k; n < max && (k = in.read(b, n, max - n)) > 0; ) n += k;
        return new String(b, 0, n, java.nio.charset.StandardCharsets.UTF_8);
    }

    private static android.content.BroadcastReceiver picks;  // of the last share menu, while no target was picked

    /** Android's share menu with these logs attached and the app and device in the text */
    static void share(MainActivity a, SharedPreferences prefs, List<File> logs, Consumer<MainActivity> then, Consumer<MainActivity> cancelled) {
        if (logs.isEmpty()) return;
        if (MainActivity.isTv(a)) {
            a.saveFiles(logs, false, then, cancelled);
            return;
        }
        ArrayList<Uri> uris = new ArrayList<>();
        ArrayList<String> names = new ArrayList<>();
        for (File f : logs) {
            uris.add(CrashLogProvider.uri(f));
            names.add(f.getName());
        }
        Intent send = new Intent(uris.size() == 1 ? Intent.ACTION_SEND : Intent.ACTION_SEND_MULTIPLE);
        send.setType("text/plain");
        if (uris.size() == 1) send.putExtra(Intent.EXTRA_STREAM, uris.get(0));
        else send.putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris);
        ClipData clip = ClipData.newRawUri(logs.get(0).getName(), uris.get(0));
        for (int i = 1; i < uris.size(); i++) clip.addItem(new ClipData.Item(uris.get(i)));
        send.setClipData(clip);
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        send.putExtra(Intent.EXTRA_SUBJECT, a.getString(R.string.crash_subject));
        send.putExtra(Intent.EXTRA_TEXT, about(a));
        // told when the user picked a target (not when the menu is cancelled): then the logs count
        // as shared
        Context app = a.getApplicationContext();
        if (picks != null) app.unregisterReceiver(picks);
        picks = new android.content.BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent i) {
                java.util.Set<String> s = shared(prefs);
                s.addAll(names);
                prefs.edit().putStringSet("crash_shared", s).apply();
                app.unregisterReceiver(this);
                picks = null;
            }
        };
        OwnReceiver.register(app, ACTION_SHARED, picks);
        android.app.PendingIntent picked = android.app.PendingIntent.getBroadcast(a, 0,
                new Intent(ACTION_SHARED).setPackage(a.getPackageName()),
                android.app.PendingIntent.FLAG_UPDATE_CURRENT | android.app.PendingIntent.FLAG_IMMUTABLE);
        a.startActivity(Intent.createChooser(send, a.getString(R.string.crash_share), picked.getIntentSender()));
        then.accept(a);
    }

    /**
     * About > Share game log: a dialog says what is shared (and that nothing personal is), with a
     * switch to add the save files; Share collects it (shareGameLog).
     */
    static void askGameLog(Activity a, SharedPreferences prefs) {
        boolean[] saves = {false};
        boolean tv = MainActivity.isTv(a);
        GameDialog d = new GameDialog(a).title(R.string.game_log_share)
                .message(a.getString(R.string.game_log_text) + (tv ? "" : " " + a.getString(R.string.game_log_where)) + "\n\n" + a.getString(R.string.game_log_saves_text))
                .toggle(a.getString(R.string.game_log_saves), false, on -> saves[0] = on)
                .button(R.string.opt_cancel, null).destructive();
        if (!tv) d.button(R.string.crash_github, () -> {
            String head = gameLogHead(a, prefs, false, false);
            reportOnGitHub(a, prefs, () -> head, true, () -> askGameLog(a, prefs), () -> {});
        });
        d.button(tv ? R.string.backup_save_file : R.string.game_log_share_button, () -> shareGameLog(a, prefs, saves[0])).show();
    }

    private static String gameLogHead(Activity a, SharedPreferences prefs, boolean saves, boolean zone) {
        updateInfo(a, prefs);
        return CrashReport.GAME_LOG + new java.text.SimpleDateFormat(zone ? "yyyy-MM-dd HH:mm:ss Z" : "yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date())
                + "\n" + Native.reportInfo()
                + "  save files: " + (saves ? "included" : "not included") + "\n";
    }

    static void shareGameLog(Activity a, SharedPreferences prefs, boolean saves) {
        String head = gameLogHead(a, prefs, saves, true);
        new Thread(() -> {
            File zip = writeGameLog(a, head, saves);
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed()) return;
                if (zip == null) {
                    android.widget.Toast.makeText(a, R.string.game_log_failed, android.widget.Toast.LENGTH_LONG).show();
                    return;
                }
                if (MainActivity.isTv(a)) {
                    ((MainActivity) a).saveFiles(List.of(zip), saves, x -> {}, x -> {});
                    return;
                }
                Uri u = CrashLogProvider.uri(zip);
                Intent send = new Intent(Intent.ACTION_SEND).setType("application/zip").putExtra(Intent.EXTRA_STREAM, u);
                send.setClipData(ClipData.newRawUri(zip.getName(), u));
                send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                send.putExtra(Intent.EXTRA_SUBJECT, a.getString(R.string.game_log_subject));
                send.putExtra(Intent.EXTRA_TEXT, about(a));
                a.startActivity(Intent.createChooser(send, a.getString(R.string.game_log_share)));
            });
        }, "game-log").start();
    }

    private static void addLog(java.io.Writer w, int pid) throws java.io.IOException {
        Process p = new ProcessBuilder("logcat", "-d", "-v", "threadtime", "--pid=" + pid).redirectErrorStream(true).start();
        try (java.io.BufferedReader rd = new java.io.BufferedReader(new java.io.InputStreamReader(p.getInputStream(),
                java.nio.charset.StandardCharsets.UTF_8))) {
            for (String l; (l = rd.readLine()) != null; )
                w.write(CrashReport.scrub(l) + "\n");
        }
    }

    private static File writeGameLog(Context c, String head, boolean saves) {
        File d = dir(c);
        //noinspection ResultOfMethodCallIgnored
        d.mkdirs();
        File[] old = d.listFiles((x, n) -> isGameLogName(n));
        if (old != null)
            for (File f : old) //noinspection ResultOfMethodCallIgnored
                f.delete();
        String when = new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", java.util.Locale.US).format(new java.util.Date());
        String name = "superpaperflip_game_" + appVersion(c) + "_" + when;
        File zip = new File(d, name + ".zip");
        try (java.util.zip.ZipOutputStream out = new java.util.zip.ZipOutputStream(new java.io.FileOutputStream(zip))) {
            out.putNextEntry(new java.util.zip.ZipEntry(name + ".log"));
            java.io.Writer w = new java.io.OutputStreamWriter(out, java.nio.charset.StandardCharsets.UTF_8);
            for (String l : head.split("\n")) w.write(CrashReport.scrub(l) + "\n");
            if (PrepareService.Job.pid() > 0) {
                w.write("  [log of the preparation]\n");
                addLog(w, PrepareService.Job.pid());
            }
            w.write("  [log]\n");
            addLog(w, android.os.Process.myPid());
            w.flush();
            out.closeEntry();
            if (saves) addSaves(out, Folders.save(c), "save/");
            return zip;
        } catch (java.io.IOException e) {
            android.util.Log.w("superpaperflip", "game log: " + CrashReport.kind(e));
            //noinspection ResultOfMethodCallIgnored
            zip.delete();
            return null;
        }
    }

    // settings that say nothing about a problem, or something about the player
    private static final java.util.Set<String> SKIP = new java.util.HashSet<>(Arrays.asList(MainActivity.GAME_NAME, "device_id", "crash_seen_ms", "crash_shared", "exit_seen_ms"));

    /**
     * The crash log's "app" section (runtime/src/crash_info.h): app version, Android, device, screen,
     * memory, controllers by USB IDs, and the settings. No personal data: no names, accounts or
     * paths (a setting holding a path or URI is left out).
     */
    static void updateInfo(Activity a, SharedPreferences prefs) { Native.setCrashInfo("app", appInfo(a, prefs)); }

    static android.app.ActivityManager.MemoryInfo memory(Context c) {
        android.app.ActivityManager am = (android.app.ActivityManager) c.getSystemService(Context.ACTIVITY_SERVICE);
        android.app.ActivityManager.MemoryInfo mi = new android.app.ActivityManager.MemoryInfo();
        if (am != null) am.getMemoryInfo(mi);
        return mi;
    }

    static String appInfo(Activity a, SharedPreferences prefs) {
        StringBuilder s = new StringBuilder();
        s.append(about(a)).append(", ").append(Build.SUPPORTED_ABIS.length > 0 ? Build.SUPPORTED_ABIS[0] : "?").append('\n');
        android.app.ActivityManager.MemoryInfo mi = memory(a);
        android.view.Display d = a.getWindowManager().getDefaultDisplay();
        android.graphics.Point size = new android.graphics.Point();
        d.getRealSize(size);
        s.append(String.format(java.util.Locale.ROOT, "memory %.1f GB (%.1f GB free at start), screen %dx%d at %.0f Hz, %d display(s)\n",
                mi.totalMem / 1e9, mi.availMem / 1e9, size.x, size.y, d.getRefreshRate(),
                ((android.hardware.display.DisplayManager) a.getSystemService(Context.DISPLAY_SERVICE)).getDisplays().length));
        StringBuilder pads = new StringBuilder();
        for (int id : android.view.InputDevice.getDeviceIds()) {
            android.view.InputDevice dev = android.view.InputDevice.getDevice(id);
            if (dev == null || dev.isVirtual()) continue;
            int src = dev.getSources();
            if ((src & android.view.InputDevice.SOURCE_GAMEPAD) == android.view.InputDevice.SOURCE_GAMEPAD
                    || (src & android.view.InputDevice.SOURCE_JOYSTICK) == android.view.InputDevice.SOURCE_JOYSTICK)
                pads.append(String.format(java.util.Locale.ROOT, " %04x:%04x", dev.getVendorId(), dev.getProductId()));
        }
        s.append("controllers (USB vendor:product):").append(pads.length() > 0 ? pads : " none").append('\n');
        String commit = Native.buildCommit();
        s.append("app commit ").append(commit.isEmpty() ? "unknown" : commit).append('\n');
        final File dll = Lossless.dll(a);
        s.append("Lossless.dll: ").append(dll.isFile() ? dll.length() + " bytes" : "none").append('\n');
        s.append(graphics()).append('\n');
        s.append(settings(prefs.getAll()));
        if (SafeStart.on) s.append("\nsafe mode: yes, the game changes and picture settings above are not in use");
        return s.toString();
    }

    static String settings(java.util.Map<String, ?> all) {
        StringBuilder s = new StringBuilder("settings:");
        for (java.util.Map.Entry<String, ?> e : new java.util.TreeMap<>(all).entrySet()) {
            String v = String.valueOf(e.getValue()).replace("\n", "; ");
            if (SKIP.contains(e.getKey()) || e.getKey().contains("@") || v.contains("/") || v.contains(":")) continue;  // @: what Android calls one controller
            s.append(' ').append(e.getKey()).append('=').append(v);
        }
        return s.toString();
    }

    private static String[] gl;

    private static String graphics() {
        String[] g = gl();
        return CrashReport.GRAPHICS + (g[0].isEmpty() ? "unknown GPU" : g[0]) + CrashReport.DRIVER + g[1];
    }

    private static synchronized String[] gl() {
        if (gl != null) return gl;
        gl = new String[] {"", ""};
        android.opengl.EGLDisplay d = android.opengl.EGL14.eglGetDisplay(android.opengl.EGL14.EGL_DEFAULT_DISPLAY);
        int[] v = new int[2];
        if (d == android.opengl.EGL14.EGL_NO_DISPLAY || !android.opengl.EGL14.eglInitialize(d, v, 0, v, 1)) return gl;
        android.opengl.EGLConfig[] cfg = new android.opengl.EGLConfig[1];
        int[] n = new int[1];
        int[] want = {android.opengl.EGL14.EGL_RENDERABLE_TYPE, android.opengl.EGL14.EGL_OPENGL_ES2_BIT,
                android.opengl.EGL14.EGL_SURFACE_TYPE, android.opengl.EGL14.EGL_PBUFFER_BIT, android.opengl.EGL14.EGL_NONE};
        if (!android.opengl.EGL14.eglChooseConfig(d, want, 0, cfg, 0, 1, n, 0) || n[0] == 0) return gl;
        android.opengl.EGLContext ctx = android.opengl.EGL14.eglCreateContext(d, cfg[0], android.opengl.EGL14.EGL_NO_CONTEXT,
                new int[] {android.opengl.EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, android.opengl.EGL14.EGL_NONE}, 0);
        android.opengl.EGLSurface surface = android.opengl.EGL14.eglCreatePbufferSurface(d, cfg[0],
                new int[] {android.opengl.EGL14.EGL_WIDTH, 1, android.opengl.EGL14.EGL_HEIGHT, 1, android.opengl.EGL14.EGL_NONE}, 0);
        if (ctx != android.opengl.EGL14.EGL_NO_CONTEXT && surface != android.opengl.EGL14.EGL_NO_SURFACE
                && android.opengl.EGL14.eglMakeCurrent(d, surface, surface, ctx)) {
            String name = android.opengl.GLES20.glGetString(android.opengl.GLES20.GL_RENDERER);
            String version = android.opengl.GLES20.glGetString(android.opengl.GLES20.GL_VERSION);
            version = version != null ? version.trim() : "";
            gl = new String[] {name != null ? name.trim() : "", version.contains(" (") ? version.substring(0, version.indexOf(" (")) : version};
            android.opengl.EGL14.eglMakeCurrent(d, android.opengl.EGL14.EGL_NO_SURFACE, android.opengl.EGL14.EGL_NO_SURFACE,
                    android.opengl.EGL14.EGL_NO_CONTEXT);
        }
        if (surface != android.opengl.EGL14.EGL_NO_SURFACE) android.opengl.EGL14.eglDestroySurface(d, surface);
        if (ctx != android.opengl.EGL14.EGL_NO_CONTEXT) android.opengl.EGL14.eglDestroyContext(d, ctx);
        return gl;
    }

    static String versionAndBuild(Context c) {
        try {
            android.content.pm.PackageInfo pi = c.getPackageManager().getPackageInfo(c.getPackageName(), 0);
            return pi.versionName + " (" + pi.getLongVersionCode() + ")";
        } catch (Exception e) {
            return "?";
        }
    }

    // what a bug report needs besides the log (which names the GPU and driver): the app version and
    // the device
    private static String about(Context c) {
        String version = versionAndBuild(c);
        if ((c.getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0) version += " debug";
        String soc = Build.VERSION.SDK_INT >= 31 ? ", " + Build.SOC_MANUFACTURER + " " + Build.SOC_MODEL : "";
        return "App " + version + ", Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + "), " + Build.MANUFACTURER + " "
                + Build.MODEL + soc;
    }
}
