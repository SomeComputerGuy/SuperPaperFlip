package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.content.SharedPreferences;

/** The language of the app; the game has it too where the player's copy knows it (the European discs know five). */
final class AppLanguage {
    static final String[] LANGUAGES = {"en", "fr", "de", "it", "es", "nl", "pt", "ru", "ja"};
    static final String[] NAMES = {"English", "Français", "Deutsch", "Italiano", "Español", "Nederlands", "Português", "Русский", "日本語"};

    private AppLanguage() {}

    /** the number of the one in use */
    static int now(Context c, SharedPreferences p) {
        String l = p.getString("language", "");
        if (l.isEmpty()) l = c.getResources().getConfiguration().getLocales().get(0).getLanguage();
        for (int i = 0; i < LANGUAGES.length; i++) if (LANGUAGES[i].equals(l)) return i;
        return 0;
    }
}
