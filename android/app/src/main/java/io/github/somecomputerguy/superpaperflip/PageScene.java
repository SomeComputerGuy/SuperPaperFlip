package io.github.somecomputerguy.superpaperflip;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.Paint;
import java.util.HashMap;
import java.util.Map;

/** The opened game's own picture behind the pages: its title, its logo and its cast (runtime/src/art/scene.h). It goes on from page to page. */
final class PageScene {
    static final int PAGES = 0, SECOND = 1;  // who shows it: the pages, the device's second screen
    private static final int OF = 8, MOST = 128;  // numbers for each sprite, see jni_main.cpp; sprites
    private static final float IN = 0.6f;

    private static final Map<Integer, Bitmap> pictures = new HashMap<>();
    private static final float[] sprites = new float[OF * MOST];
    private static final Matrix matrix = new Matrix();
    private static final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
    private static Bitmap cross;
    private static Bitmap[] dash;
    private static int number;
    private static float since;

    private PageScene() {}

    /** How much of it is to be seen, 0 to 1. */
    static float shown(float t) {
        int now = Native.scene();
        if (now != number) {
            pictures.clear();
            cross = null;
            dash = null;
            number = now;
            since = t;
        }
        return number == 0 ? 0 : Math.min(1, (t - since) / IN);
    }

    private static Bitmap bitmap(int[] all) {
        Bitmap b = Bitmap.createBitmap(all, 2, all[0], all[0], all[1], Bitmap.Config.ARGB_8888);
        b.setHasMipMap(true);
        return b;
    }

    /** The game's red X over a button; false: it is not there yet. */
    static boolean cross(Canvas canvas, android.graphics.RectF to) {
        if (number == 0) return false;
        if (cross == null) {
            int[] all = Native.sceneCross();
            if (all[0] == 0) return true;
            cross = bitmap(all);
        }
        paint.setAlpha(255);
        canvas.drawBitmap(cross, null, to, paint);
        return true;
    }

    /** Dashell as it flies at this time, its nose to the left; null: it is not there yet. */
    static Bitmap dash(float t) {
        if (number == 0) return null;
        if (dash == null) dash = new Bitmap[Native.sceneDashes()];
        if (dash.length == 0) return null;
        int i = (int) (t * 30) % dash.length;
        if (dash[i] == null) dash[i] = bitmap(Native.sceneDash(i));
        return dash[i];
    }

    static void draw(int at, Canvas canvas, float t, float shown) {
        int n = Native.drawScene(at, t, sprites);
        for (int id : Native.sceneGone(at)) pictures.remove(id);
        for (int i = 0; i < n; i++) {
            int from = i * OF, id = (int) sprites[from];
            Bitmap b = pictures.get(id);
            if (b == null) {
                b = bitmap(Native.scenePicture(at, i));
                pictures.put(id, b);
            }
            float w = sprites[from + 3] / b.getWidth(), h = sprites[from + 4] / b.getHeight();
            matrix.setTranslate(-b.getWidth() / 2f, -b.getHeight() / 2f);
            matrix.postScale(sprites[from + 7] > 0 ? -w : w, h);
            matrix.postRotate(sprites[from + 5]);
            matrix.postTranslate(sprites[from + 1], sprites[from + 2]);
            paint.setAlpha(Math.round(255 * sprites[from + 6] * shown));
            canvas.drawBitmap(b, matrix, paint);
        }
    }

    /** One of the two does not show it any more: the pages when the game is there. */
    static void close(int at) {
        int[] gone = Native.closeScene(at);
        if (gone != null) {
            for (int id : gone) pictures.remove(id);
            return;
        }
        pictures.clear();
        cross = null;
        dash = null;
        number = 0;
    }
}
