package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.KeyEvent;
import android.view.View;

import java.util.HashSet;
import java.util.Set;

/** A controller with what is printed on its buttons and, beside them, what they do; the ones that are held are lit. */
final class PadPicture extends View {
    static final int[] CODES = {KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y,
            KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_START,
            KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR, KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT};
    private static final String[] TAGS = {"2", "1", "A", "1+2", "A", "\u2248", "\u2248", "\u2026", null, "\u2212", null, "\u25B2", "\u25BC", "\u25C0", "\u25B6"};  // of the Remote
    private static final float WIDE = 1000, TALL = 580;
    private static final int INK = GameUi.INK, EDGE = 0xFF0089A3, WHITE = 0xFFFFFFFF, BODY = 0xFFDCD6BE, SHOULDER = 0xFFC9C2A6, GREY = 0xFF55626B, FACE = 0xFF4A565E, STICK = 0xFF3D474E;

    final Set<Integer> held = new HashSet<>();
    private final InputMapper m;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private float k, left, top;

    PadPicture(Context c, InputMapper m) {
        super(c);
        this.m = m;
    }

    private String tag(int code) {
        final int f = m.function(code);
        if (f < 0) return "\u2014";
        if (f == InputMapper.OPTIONS || f == InputMapper.OPTIONS_TOO) return getContext().getString(R.string.menu_button_settings);
        return f < TAGS.length ? TAGS[f] : "\u2026";
    }

    private RectF at(float l, float t, float r, float b) { return new RectF(left + l * k, top + t * k, left + r * k, top + b * k); }

    private void shape(Canvas c, RectF r, float radius, float line, int edge, int fill) {
        p.setStyle(Paint.Style.FILL);
        p.setColor(fill);
        c.drawRoundRect(r, radius * k, radius * k, p);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(line * k);
        p.setColor(edge);
        c.drawRoundRect(r, radius * k, radius * k, p);
    }

    private void text(Canvas c, String t, float x, float y, float size, int color, float room) {
        p.setStyle(Paint.Style.FILL);
        p.setColor(color);
        p.setTextSize(size * k);
        final float w = p.measureText(t);
        if (w > room * k) p.setTextSize(size * k * room * k / w);
        c.drawText(t, left + x * k, top + y * k - (p.descent() + p.ascent()) / 2, p);
    }

    private int fill(int code, int usual) { return held.contains(code) ? GameUi.YELLOW : usual; }

    private void tagAt(Canvas c, int code, float x, float y) {
        final String t = tag(code);
        p.setTextSize(30 * k);
        final float half = Math.max(20, Math.min(75, (p.measureText(t) / k + 18) / 2));
        shape(c, at(x - half, y - 19, x + half, y + 19), 10, 2, EDGE, fill(code, WHITE));
        text(c, t, x, y, 30, EDGE, 2 * half - 8);
    }

    private void shoulder(Canvas c, int code, float x, float y, float tag) {
        shape(c, at(x, y, x + 180, y + 46), 18, 3, INK, fill(code, SHOULDER));
        text(c, m.shortMark(code), x + 90, y + 23, 28, INK, 160);
        tagAt(c, code, tag, y + 23);
    }

    private void cross(Canvas c, int code, float x, float y, int dx, int dy) {
        shape(c, at(x - 30, y - 30, x + 30, y + 30), 8, 3, INK, fill(code, GREY));
        tagAt(c, code, x + dx * 75, y + dy * 68);
    }

    private void face(Canvas c, int code, float x, float y, int dx, int dy) {
        shape(c, at(x - 33, y - 33, x + 33, y + 33), 33, 3, INK, fill(code, FACE));
        if (m.sony()) symbol(c, code, left + x * k, top + y * k);
        else text(c, m.shortMark(code), x, y, 34, held.contains(code) ? INK : WHITE, 50);
        tagAt(c, code, x + dx * 85, y + dy * 57);
    }

    private void symbol(Canvas c, int code, float x, float y) {
        final float r = 15 * k;
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(5 * k);
        switch (code) {
            case KeyEvent.KEYCODE_BUTTON_A:
                p.setColor(0xFF8DB8F0);
                c.drawLine(x - r, y - r, x + r, y + r, p);
                c.drawLine(x - r, y + r, x + r, y - r, p);
                break;
            case KeyEvent.KEYCODE_BUTTON_B:
                p.setColor(0xFFFF7A7A);
                c.drawCircle(x, y, r, p);
                break;
            case KeyEvent.KEYCODE_BUTTON_X:
                p.setColor(0xFFF0A0D0);
                c.drawRect(x - r, y - r, x + r, y + r, p);
                break;
            default:
                p.setColor(0xFF5CD6B0);
                final Path t = new Path();
                t.moveTo(x, y - r * 1.1f);
                t.lineTo(x + r * 1.1f, y + r * 0.8f);
                t.lineTo(x - r * 1.1f, y + r * 0.8f);
                t.close();
                c.drawPath(t, p);
        }
    }

    private void small(Canvas c, int code, float x) {
        shape(c, at(x - 40, 184, x + 40, 216), 16, 3, INK, fill(code, GREY));
        text(c, m.shortMark(code), x, 240, 24, INK, 110);
        tagAt(c, code, x, 156);
    }

    private void stick(Canvas c, int code, float x) {
        shape(c, at(x - 50, 320, x + 50, 420), 50, 3, INK, fill(code, STICK));
        text(c, m.shortMark(code), x, 370, 26, held.contains(code) ? INK : WHITE, 80);
        tagAt(c, code, x, 455);
    }

    @Override
    protected void onDraw(Canvas c) {
        k = Math.min(getWidth() / WIDE, getHeight() / TALL);
        left = (getWidth() - WIDE * k) / 2;
        top = (getHeight() - TALL * k) / 2;
        p.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
        p.setTextAlign(Paint.Align.CENTER);
        final Path body = new Path();
        body.addRoundRect(at(120, 130, 880, 420), 140 * k, 140 * k, Path.Direction.CW);
        body.addOval(at(110, 270, 390, 550), Path.Direction.CW);
        body.addOval(at(610, 270, 890, 550), Path.Direction.CW);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(8 * k);
        p.setColor(INK);
        c.drawPath(body, p);
        p.setStyle(Paint.Style.FILL);
        p.setColor(BODY);
        c.drawPath(body, p);
        shoulder(c, KeyEvent.KEYCODE_BUTTON_L2, 150, 24, 66);
        shoulder(c, KeyEvent.KEYCODE_BUTTON_L1, 150, 78, 66);
        shoulder(c, KeyEvent.KEYCODE_BUTTON_R2, 670, 24, 934);
        shoulder(c, KeyEvent.KEYCODE_BUTTON_R1, 670, 78, 934);
        cross(c, KeyEvent.KEYCODE_DPAD_UP, 250, 235, 0, -1);
        cross(c, KeyEvent.KEYCODE_DPAD_DOWN, 250, 325, 0, 1);
        cross(c, KeyEvent.KEYCODE_DPAD_LEFT, 205, 280, -1, 0);
        cross(c, KeyEvent.KEYCODE_DPAD_RIGHT, 295, 280, 1, 0);
        for (int i = 0; i < 4; i++) {
            final int code = CODES[i];
            switch (m.place(code)) {
                case InputMapper.NORTH: face(c, code, 750, 210, 0, -1); break;
                case InputMapper.SOUTH: face(c, code, 750, 350, 0, 1); break;
                case InputMapper.WEST: face(c, code, 680, 280, -1, 0); break;
                default: face(c, code, 820, 280, 1, 0); break;
            }
        }
        small(c, KeyEvent.KEYCODE_BUTTON_SELECT, 440);
        small(c, KeyEvent.KEYCODE_BUTTON_START, 560);
        stick(c, KeyEvent.KEYCODE_BUTTON_THUMBL, 400);
        stick(c, KeyEvent.KEYCODE_BUTTON_THUMBR, 600);
    }
}
