package io.github.somecomputerguy.superpaperflip;

final class Native {
    private Native() {}

    static native void init(String workDir, String saveDir, String cacheDir, String codeDir);
    static native void setCrashInfo(String section, String text);
    static native String buildCommit();
    static native String licenses();
}
