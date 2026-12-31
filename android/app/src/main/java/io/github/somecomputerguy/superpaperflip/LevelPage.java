package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.View;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/** The page of a level on the second screen, the part of the story, HP, score and coins, for now with plain shapes and words, and the map of the room. */
final class LevelPage extends View {
    private static final float WIDE = 1240, TALL = 1080, EDGE = 24, GAP = 24, TAG_TALL = 96, ROW_TALL = 120, ROUND = 16, TEXT = 56, SMALL = 34;
    private static final float GROUND = 0.1f, PLATE = 0.2f;  // how bright: the panel wears where a still picture shines
    private static final int LETTERS = 0xFFE6E6E6, FAINT = 0xFF9A9A9A, HP = 0xFFD84848, SCORE = 0xFF4C8CE0;
    /** by chapter; the first one is for all that is in none */
    private static final int[] COLOURS = {0xFF8C8C9C, 0xFF58B858, 0xFFB070D0, 0xFFE0A040, 0xFF5080E0, 0xFFC08050, 0xFFD05858, 0xFF60C0D0, 0xFF707080};

    private static final int PAPER = 0xFFB79A6B, INK = 0xFF2A2018;  // PAPER as in room_plan.h
    private static final int MOST = 256;  // pictures on the map

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG), smooth = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Path round = new Path();
    private int[] values = new int[Native.SECOND_VALUES];
    private float[] map = new float[0], sprites = new float[MOST * Native.SPRITE];
    private final Map<Integer, Bitmap> pictures = new HashMap<>();
    private final RectF field = new RectF(), place = new RectF();

    LevelPage(Context c) { super(c); }

    /** It is drawn again only when something of it is new. */
    void show(int[] now, float seconds) {
        float[] then = map(COLOURS[now[Native.CHAPTER]], seconds);
        if (Arrays.equals(now, values) && Arrays.equals(then, map)) return;
        values = now.clone();
        map = then;
        invalidate();
    }

    private float scale() { return Math.min(getWidth() / WIDE, getHeight() / TALL); }

    private float[] map(int colour, float seconds) {
        float scale = scale();
        field.set(EDGE * scale, (EDGE + TAG_TALL + GAP + ROW_TALL + GAP) * scale, getWidth() - EDGE * scale, getHeight() - EDGE * scale);
        int w = Math.round(field.width()), h = Math.round(field.height());
        int count = w > 0 && h > 0 ? Native.secondMap(w, h, scale, colour, seconds, sprites) : 0;
        Set<Integer> there = new HashSet<>();
        int[] size = new int[2];
        for (int i = 0; i < count; i++) {
            int which = (int) sprites[i * Native.SPRITE];
            there.add(which);
            if (pictures.containsKey(which)) continue;
            ByteBuffer pixels = Native.secondPicture(i, size);
            Bitmap b = Bitmap.createBitmap(size[0], size[1], Bitmap.Config.ARGB_8888);
            b.copyPixelsFromBuffer(pixels);
            pictures.put(which, b);
        }
        pictures.keySet().retainAll(there);
        return Arrays.copyOf(sprites, count * Native.SPRITE);
    }

    private void drawMap(Canvas canvas, float scale) {
        if (map.length == 0) return;
        canvas.save();
        round.reset();
        round.addRoundRect(field, ROUND * scale, ROUND * scale, Path.Direction.CW);
        canvas.clipPath(round);
        canvas.drawColor(PAPER);
        for (int i = 0; i < map.length; i += Native.SPRITE) {
            Bitmap b = pictures.get((int) map[i]);
            if (b == null) continue;
            place.set(map[i + 1], map[i + 2], map[i + 1] + map[i + 3], map[i + 2] + map[i + 4]);
            place.offset(field.left, field.top);
            smooth.setAlpha(Math.round(255 * map[i + 5]));
            canvas.drawBitmap(b, null, place, smooth);
            if (map[i + 6] < 2) continue;
            String many = String.valueOf((int) map[i + 6]);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(8 * scale);
            text(canvas, many, place.right, place.bottom - 8 * scale, SMALL * scale, INK, Paint.Align.CENTER);
            paint.setStyle(Paint.Style.FILL);
            text(canvas, many, place.right, place.bottom - 8 * scale, SMALL * scale, Color.WHITE, Paint.Align.CENTER);
        }
        canvas.restore();
    }

    static int shade(int colour, float bright) {
        return Color.rgb(Math.round(Color.red(colour) * bright), Math.round(Color.green(colour) * bright), Math.round(Color.blue(colour) * bright));
    }

    @Override
    protected void onDraw(Canvas canvas) {
        int colour = COLOURS[values[Native.CHAPTER]];
        canvas.drawColor(shade(colour, GROUND));
        paint.setTypeface(Lettering.ready(getContext()) ? Lettering.face() : Typeface.DEFAULT_BOLD);
        float scale = scale(), wide = getWidth() / scale - 2 * EDGE, y = EDGE;
        drawMap(canvas, scale);
        canvas.save();
        canvas.scale(scale, scale);
        if (values[Native.CHAPTER] > 0) {
            plate(canvas, EDGE, y, 200, TAG_TALL, colour, 0.5f);
            text(canvas, String.format(Locale.ROOT, "%d-%d", values[Native.CHAPTER], values[Native.PART]), EDGE + 100, y + TAG_TALL / 2, TEXT, LETTERS, Paint.Align.CENTER);
        }
        y += TAG_TALL + GAP;
        float part = (wide - 2 * GAP) / 3;
        int next = values[Native.NEXT_SCORE];
        counter(canvas, 0, y, part, colour, R.string.page_hp, values[Native.HP] + " / " + values[Native.MOST_HP], HP, (float) values[Native.HP] / Math.max(1, values[Native.MOST_HP]));
        counter(canvas, 1, y, part, colour, R.string.page_score, values[Native.SCORE] + (next > 0 ? " / " + next : ""), SCORE, next > 0 ? (float) values[Native.SCORE] / next : 1);
        counter(canvas, 2, y, part, colour, R.string.page_coins, String.valueOf(values[Native.COINS]), 0, 0);
        canvas.restore();
    }

    private void plate(Canvas canvas, float x, float y, float w, float h, int colour, float bright) {
        paint.setColor(shade(colour, bright));
        canvas.drawRoundRect(x, y, x + w, y + h, ROUND, ROUND, paint);
    }

    private void text(Canvas canvas, String s, float x, float middle, float size, int colour, Paint.Align align) {
        paint.setColor(colour);
        paint.setTextSize(size);
        paint.setTextAlign(align);
        canvas.drawText(s, x, middle - (paint.ascent() + paint.descent()) / 2, paint);
    }

    /** A word, the number, and how full it is. */
    private void counter(Canvas canvas, int at, float y, float w, int colour, int word, String number, int bar, float full) {
        float x = EDGE + at * (w + GAP), in = 20;
        plate(canvas, x, y, w, ROW_TALL, colour, PLATE);
        text(canvas, getContext().getString(word), x + in, y + 32, SMALL, FAINT, Paint.Align.LEFT);
        paint.setTextSize(TEXT);
        float fits = Math.min(1, (w - 2 * in) / paint.measureText(number));
        text(canvas, number, x + w - in, y + 74, TEXT * fits, LETTERS, Paint.Align.RIGHT);
        if (bar == 0) return;
        float top = y + ROW_TALL - 14, right = x + w - in;
        paint.setColor(shade(colour, 0.35f));
        canvas.drawRect(x + in, top, right, top + 6, paint);
        paint.setColor(shade(bar, 0.8f));
        canvas.drawRect(x + in, top, x + in + (right - x - in) * Math.max(0, Math.min(1, full)), top + 6, paint);
    }
}
