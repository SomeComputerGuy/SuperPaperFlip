package io.github.somecomputerguy.superpaperflip;

import android.graphics.Bitmap;
import android.graphics.BitmapShader;
import android.graphics.BlendMode;
import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import java.util.HashMap;
import java.util.Map;

/** The opened game's own picture behind the pages: its title, its logo and its cast (runtime/src/art/scene.h). It goes on from page to page. */
final class PageScene {
    static final int PAGES = 0, SECOND = 1;  // who shows it: the pages, the device's second screen
    private static final int BAR = 2, FRONT = 3, OF = 10, MOST = 128;  // numbers for each sprite, see jni_main.cpp; sprites

    private static final Map<Integer, Bitmap> pictures = new HashMap<>();
    private static final Map<Integer, Paint> sheets = new HashMap<>();
    private static final float[] sprites = new float[OF * MOST];
    private static float[] places = new float[1 << 14], parts = new float[1 << 14];
    private static int[] colours = new int[1 << 13];
    private static final Matrix matrix = new Matrix();
    private static final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
    private static Bitmap cross;
    private static int number;

    private PageScene() {}

    /** It is there; from then on it stays. */
    static boolean there() {
        int now = Native.scene();
        if (now != number) {
            forget();
            number = now;
        }
        return number != 0;
    }

    private static void forget() {
        pictures.clear();
        sheets.clear();
        cross = null;
        number = 0;
    }

    private static void forget(int[] gone) {
        for (int id : gone) {
            pictures.remove(id);
            sheets.remove(id);
        }
    }

    private static Bitmap bitmap(int[] all) {
        Bitmap b = Bitmap.createBitmap(all, 2, all[0], all[0], all[1], Bitmap.Config.ARGB_8888);
        b.setHasMipMap(true);
        return b;
    }

    /** The game's red X over a button; false: it is not there yet. */
    static boolean cross(Canvas canvas, RectF to) {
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

    /** Dashell as it flies at this time, its nose to the right, around x, y; false: it is not there (yet). */
    static boolean dash(Canvas canvas, float t, float x, float y, float wide) {
        int n = number == 0 ? 0 : Native.drawDash(t, x, y, wide, sprites);
        draw(BAR, canvas, n);
        return n > 0;
    }

    /** What flies in front of the pages, after draw(). */
    static void front(Canvas canvas) { draw(FRONT, canvas, number == 0 ? 0 : Native.drawFront(sprites)); }

    static void draw(int at, Canvas canvas, float t) {
        int n = Native.drawScene(at, t, sprites);
        forget(Native.sceneGone(at));
        draw(at, canvas, n);
    }

    private static void draw(int at, Canvas canvas, int n) {
        int corners = 0;
        for (int i = 0; i < n; i++) corners = Math.max(corners, (int) (sprites[i * OF + 7] + sprites[i * OF + 8]));
        if (corners > colours.length) {
            places = new float[4 * corners];
            parts = new float[4 * corners];
            colours = new int[2 * corners];
        }
        if (corners > 0) Native.sceneCorners(at, places, parts, colours);
        for (int i = 0; i < n; i++) {
            int from = i * OF, id = (int) sprites[from], first = (int) sprites[from + 7], count = (int) sprites[from + 8];
            Bitmap b = pictures.get(id);
            if (b == null) {
                b = bitmap(Native.scenePicture(at, i));
                pictures.put(id, b);
            }
            if (count > 0) {
                Paint sheet = sheets.get(id);
                if (sheet == null) {
                    sheet = new Paint(Paint.FILTER_BITMAP_FLAG);
                    sheet.setShader(new BitmapShader(b, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP));
                    sheets.put(id, sheet);
                }
                sheet.setBlendMode(sprites[from + 9] > 0 ? BlendMode.PLUS : BlendMode.SRC_OVER);
                canvas.drawVertices(Canvas.VertexMode.TRIANGLES, 2 * count, places, 2 * first, parts, 2 * first, colours, first, null, 0, 0, sheet);
                continue;
            }
            matrix.setTranslate(-b.getWidth() / 2f, -b.getHeight() / 2f);
            matrix.postScale(sprites[from + 3] / b.getWidth(), sprites[from + 4] / b.getHeight());
            matrix.postRotate(sprites[from + 5]);
            matrix.postTranslate(sprites[from + 1], sprites[from + 2]);
            paint.setAlpha(Math.round(255 * sprites[from + 6]));
            canvas.drawBitmap(b, matrix, paint);
        }
    }

    /** One of the two does not show it any more: the pages when the game is there. */
    static void close(int at) {
        int[] gone = Native.closeScene(at);
        if (gone != null) forget(gone);
        else forget();
        if (at != PAGES) return;
        cross = null;
        number = 0;
    }
}
