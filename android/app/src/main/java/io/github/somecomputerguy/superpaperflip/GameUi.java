package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.TextView;

final class GameUi {
    static final class Slice3 extends Drawable {
        private final android.graphics.Bitmap art;
        private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);
        private final float cap;
        private final Rect src = new Rect();
        private final RectF dst = new RectF();

        Slice3(android.graphics.Bitmap art, float capOfWidth) {
            this.art = art;
            cap = capOfWidth;
        }

        void bright(boolean on) {
            paint.setColorFilter(on ? new android.graphics.LightingColorFilter(0xFFFFFF, 0x383838) : null);
            invalidateSelf();
        }

        @Override public void draw(Canvas c) {
            Rect r = getBounds();
            int bw = art.getWidth(), bh = art.getHeight(), sc = Math.round(bw * cap);
            float dc = Math.min(r.width() * cap, r.height() / 2f);
            src.set(0, 0, bw, sc);
            dst.set(r.left, r.top, r.right, r.top + dc);
            c.drawBitmap(art, src, dst, paint);
            src.set(0, sc, bw, bh - sc);
            dst.set(r.left, r.top + dc, r.right, r.bottom - dc);
            c.drawBitmap(art, src, dst, paint);
            src.set(0, bh - sc, bw, bh);
            dst.set(r.left, r.bottom - dc, r.right, r.bottom);
            c.drawBitmap(art, src, dst, paint);
        }

        @Override public void setAlpha(int a) { paint.setAlpha(a); }
        @Override public void setColorFilter(ColorFilter f) { paint.setColorFilter(f); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    private static float side(Context c) {
        android.util.DisplayMetrics m = c.getResources().getDisplayMetrics();
        return AppDensity.side(c, m.widthPixels, m.heightPixels) / 1080f;
    }

    static int scrollBar(Context c) { return Math.round(16 * side(c)); }

    static int scrollGutter(Context c) { return Math.round(38 * side(c)); }

    static void themeScroll(android.widget.ScrollView v) {
        Context c = v.getContext();
        Slice3 thumb = new Slice3(android.graphics.BitmapFactory.decodeResource(c.getResources(), R.drawable.scroll_thumb), 180f / 364f);
        v.setVerticalScrollbarThumbDrawable(thumb);
        v.setVerticalScrollbarTrackDrawable(new Slice3(android.graphics.BitmapFactory.decodeResource(c.getResources(), R.drawable.scroll_track), 180f / 364f));
        int bar = scrollBar(c), gap = scrollGutter(c) - bar;
        v.setScrollBarSize(bar);
        v.setScrollBarStyle(View.SCROLLBARS_OUTSIDE_OVERLAY);
        v.setPadding(v.getPaddingLeft(), v.getPaddingTop(), v.getPaddingRight() + bar + gap, v.getPaddingBottom());
        v.setVerticalScrollBarEnabled(true);
        v.setScrollbarFadingEnabled(false);
        v.setOnTouchListener((x, e) -> {
            int a = e.getActionMasked();
            if (a == android.view.MotionEvent.ACTION_DOWN || a == android.view.MotionEvent.ACTION_MOVE) thumb.bright(true);
            else if (a == android.view.MotionEvent.ACTION_UP || a == android.view.MotionEvent.ACTION_CANCEL) thumb.bright(false);
            return false;
        });
    }

    private GameUi() {}

    static final int INK = 0xFF2E3D47, YELLOW = 0xFFF2D21C, GLOW = 0xFFFFF4AE;
    static final int GREEN = 0xFF5DBA42, GREEN_LIGHT = 0xFFB4EA86, GREEN_DARK = 0xFF2F7A22;

    static int px(Context c, float v) { return Math.round(v * c.getResources().getDisplayMetrics().density); }

    /** Our pictures are drawn at any size: `scale` screen pixels for one of theirs, or as high as their place (0). */
    static final class Plate extends Drawable {
        static final float REST = 0.94f;  // of its room, until it is selected
        private final Drawable art;
        private final float scale;
        private boolean grows;

        Plate(Context c, int id, float scale) {
            art = c.getDrawable(id).mutate();
            this.scale = scale;
        }

        static Plate box(Context c) { return new Plate(c, R.drawable.setup_box, c.getResources().getDisplayMetrics().density * 468 / 1080); }

        @Override
        public void draw(Canvas canvas) {
            Rect b = getBounds();
            float k = scale > 0 ? scale : (float) b.height() / art.getIntrinsicHeight();
            art.setBounds(0, 0, Math.round(b.width() / k), Math.round(b.height() / k));
            canvas.save();
            canvas.translate(b.left, b.top);
            if (grows && !focused(getState())) canvas.scale(REST, REST, b.width() / 2f, b.height() / 2f);
            canvas.scale(k, k);
            art.draw(canvas);
            canvas.restore();
        }

        @Override
        public boolean getPadding(Rect r) {
            if (scale <= 0 || !art.getPadding(r)) return false;
            r.set(Math.round(r.left * scale), Math.round(r.top * scale), Math.round(r.right * scale), Math.round(r.bottom * scale));
            return true;
        }

        @Override public boolean isStateful() { return grows; }

        @Override
        protected boolean onStateChange(int[] state) {
            invalidateSelf();
            return grows;
        }

        private static boolean focused(int[] state) {
            for (int s : state) if (s == android.R.attr.state_focused) return true;
            return false;
        }

        @Override public void setAlpha(int alpha) { art.setAlpha(alpha); }
        @Override public void setColorFilter(ColorFilter cf) { art.setColorFilter(cf); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    private static final int[][] STATES = {{android.R.attr.state_pressed}, {android.R.attr.state_focused}, {}};
    private static final int ON_ART = 0xFF0B1A0B;

    static TextView artButton(Context c, CharSequence text, View.OnClickListener click, boolean main) {
        TextView b = new TextView(c);
        b.setText(text);
        b.setOnClickListener(click);
        artButton(b, main);
        return b;
    }

    static void artButton(TextView b, boolean main) {
        artButton(b, main ? R.drawable.setup_btn_main : R.drawable.setup_btn_normal, R.drawable.setup_btn_pressed, main ? ON_ART : Color.WHITE);
    }

    /** It is a little larger while it is selected. */
    static void grows(TextView b) {
        StateListDrawable s = (StateListDrawable) b.getBackground();
        for (int i = 0; i < s.getStateCount(); i++) ((Plate) s.getStateDrawable(i)).grows = true;
    }

    static TextView redButton(TextView b) {
        artButton(b, R.drawable.setup_btn_red, R.drawable.setup_btn_red_pressed, Color.WHITE);
        return b;
    }

    private static void artButton(TextView b, int normal, int pressed, int text) {
        Context c = b.getContext();
        b.setGravity(Gravity.CENTER);
        b.setPadding(px(c, 14), 0, px(c, 14), 0);
        b.setTextSize(17);
        b.setMaxLines(1);
        b.setAutoSizeTextTypeUniformWithConfiguration(10, 17, 1, android.util.TypedValue.COMPLEX_UNIT_SP);
        b.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        b.setFocusable(true);
        b.setDefaultFocusHighlightEnabled(false);
        StateListDrawable s = new StateListDrawable();
        s.addState(STATES[0], new Plate(c, pressed, 0));
        s.addState(STATES[1], new Plate(c, R.drawable.setup_btn_selected, 0));
        s.addState(STATES[2], new Plate(c, normal, 0));
        b.setBackground(s);
        b.setTextColor(new android.content.res.ColorStateList(STATES, new int[] {Color.WHITE, ON_ART, text}));
    }

    /** The music's button: grey and with the game's red X while it is off. */
    static final class Speaker extends android.widget.ImageView {
        private static final float CROSS = 0.55f;
        private final RectF at = new RectF();
        private boolean on = true;

        Speaker(Context c) {
            super(c);
            pictureButton(this, R.drawable.setup_music);
        }

        void show(boolean now) {
            setContentDescription(getContext().getString(R.string.setup_music, getContext().getString(now ? R.string.opt_on : R.string.opt_off)));
            if (now == on) return;
            on = now;
            android.graphics.ColorMatrix grey = new android.graphics.ColorMatrix();
            grey.setSaturation(0);
            setColorFilter(on ? null : new android.graphics.ColorMatrixColorFilter(grey));
            invalidate();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            if (on) return;
            at.set(getWidth() * (1 - CROSS), getHeight() * (1 - CROSS), getWidth(), getHeight());
            if (!PageScene.cross(canvas, at)) postInvalidateDelayed(200);
        }
    }

    /** A button that is a picture; it is darker while it is selected or held down. */
    static void pictureButton(android.widget.ImageView b, int art) {
        b.setImageResource(art);
        b.setFocusable(true);
        b.setDefaultFocusHighlightEnabled(false);
        b.setImageTintMode(android.graphics.PorterDuff.Mode.MULTIPLY);
        b.setImageTintList(new android.content.res.ColorStateList(STATES, new int[] {0xFF9A9A9A, 0xFFB4B4B4, 0xFFFFFFFF}));
    }

    static Drawable slot(Context c, int fill, int stroke) {
        GradientDrawable g = new GradientDrawable();
        g.setCornerRadius(px(c, 14));
        g.setColor(fill);
        if (stroke != 0) g.setStroke(px(c, 3), stroke);
        return g;
    }

    static Drawable slotStates(Context c) { return states(slot(c, 0x1F000000, 0), slot(c, GLOW, YELLOW)); }

    static StateListDrawable states(Drawable normal, Drawable lit) {
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[] {android.R.attr.state_pressed}, lit);
        s.addState(new int[] {android.R.attr.state_focused}, lit);
        s.addState(new int[] {}, normal);
        return s;
    }

    static TextView pill(Context c, boolean on) {
        TextView b = artButton(c, c.getString(on ? R.string.opt_on : R.string.opt_off), null, false);
        b.setClickable(false);
        b.setFocusable(false);
        b.setAutoSizeTextTypeUniformWithConfiguration(8, 15, 1, TypedValue.COMPLEX_UNIT_SP);
        b.setDuplicateParentStateEnabled(true);
        return b;
    }

    static void drawFit(Canvas canvas, android.graphics.Bitmap b, float cx, float cy, float size, Paint p) {
        float k = size / Math.max(b.getWidth(), b.getHeight()), w = b.getWidth() * k / 2, h = b.getHeight() * k / 2;
        canvas.drawBitmap(b, null, new RectF(cx - w, cy - h, cx + w, cy + h), p);
    }

    /** The arrow of a value that can be changed; dark on the yellow plate of the selected row. */
    static final class Arrow extends Drawable {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();
        private final boolean left;

        Arrow(boolean left) {
            this.left = left;
            p.setColor(Color.WHITE);
        }

        @Override
        protected boolean onStateChange(int[] state) {
            boolean held = false, chosen = false;
            for (int s : state) {
                held |= s == android.R.attr.state_pressed;
                chosen |= s == android.R.attr.state_focused;
            }
            p.setColor(chosen && !held ? ON_ART : Color.WHITE);
            invalidateSelf();
            return true;
        }

        @Override public boolean isStateful() { return true; }

        @Override
        public void draw(Canvas canvas) {
            Rect b = getBounds();
            float w = b.width() * 0.42f, h = b.height() * 0.36f, x = b.exactCenterX(), y = b.exactCenterY(), way = left ? -1 : 1;
            path.rewind();
            path.moveTo(x - way * w / 2, y - h);
            path.lineTo(x + way * w / 2, y);
            path.lineTo(x - way * w / 2, y + h);
            path.close();
            canvas.drawPath(path, p);
        }

        @Override public void setAlpha(int alpha) { p.setAlpha(alpha); }
        @Override public void setColorFilter(ColorFilter cf) { p.setColorFilter(cf); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** A volume: the plate is blue, or yellow in the selected row, as far as it is loud, and dark beyond that. */
    static final class SliderPill extends Drawable {
        private final Plate empty, full, chosen;
        private boolean lit;
        private int level;

        SliderPill(Context c) {
            empty = new Plate(c, R.drawable.setup_btn_pressed, 0);
            full = new Plate(c, R.drawable.setup_btn_normal, 0);
            chosen = new Plate(c, R.drawable.setup_btn_selected, 0);
        }

        void level(int percent) {
            level = percent;
            invalidateSelf();
        }

        @Override
        protected boolean onStateChange(int[] state) {
            boolean now = false;
            for (int s : state) now |= s == android.R.attr.state_focused;
            if (now == lit) return false;
            lit = now;
            invalidateSelf();
            return true;
        }

        @Override public boolean isStateful() { return true; }

        @Override
        public void draw(Canvas canvas) {
            Rect b = getBounds();
            float end = b.left + b.width() * level / 100f;
            draw(canvas, empty, b, end, b.right);
            draw(canvas, lit ? chosen : full, b, b.left, end);
        }

        private static void draw(Canvas canvas, Plate plate, Rect b, float from, float to) {
            if (to <= from) return;
            canvas.save();
            canvas.clipRect(from, b.top, to, b.bottom);
            plate.setBounds(b);
            plate.draw(canvas);
            canvas.restore();
        }

        @Override public void setAlpha(int alpha) {}
        @Override public void setColorFilter(ColorFilter cf) {}
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    static final class TabPlate extends Drawable {
        private final Context c;
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);

        TabPlate(Context c) { this.c = c; }

        @Override
        public void draw(Canvas canvas) {
            RectF b = new RectF(getBounds());
            float s = px(c, 10);
            Path path = new Path();
            path.moveTo(b.left + s, b.top);
            path.lineTo(b.right, b.top);
            path.lineTo(b.right - s, b.bottom);
            path.lineTo(b.left, b.bottom);
            path.close();
            p.setStyle(Paint.Style.FILL);
            p.setColor(0xFFFFFFFF);
            p.setShader(new LinearGradient(0, b.top, 0, b.bottom, GREEN_LIGHT, GREEN, Shader.TileMode.CLAMP));
            canvas.drawPath(path, p);
            p.setShader(null);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(px(c, 3));
            p.setColor(0xCCFFFFFF);
            canvas.drawPath(path, p);
        }

        @Override public void setAlpha(int alpha) {}
        @Override public void setColorFilter(ColorFilter cf) {}
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** Buttons in a row, or in rows when they don't fit; all with one size of text. */
    static final class ButtonRows extends android.view.ViewGroup {
        static final int ONE_ROW = 3;
        private final int gap;
        boolean centre;
        private boolean stacked;

        ButtonRows(Context c, int gap) {
            super(c);
            this.gap = gap;
        }

        private boolean oneRow() { return getChildCount() <= ONE_ROW && !stacked; }

        private TextView button(int i) { return (TextView) getChildAt(i); }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            for (int i = 0; i < getChildCount(); i++) {
                button(i).setAutoSizeTextTypeWithDefaults(TextView.AUTO_SIZE_TEXT_TYPE_NONE);
                button(i).setTextSize(TypedValue.COMPLEX_UNIT_PX, baseSize(button(i)));
            }
            measureRows(wSpec, hSpec);
            sameSize();
        }

        private static int exactly(int size) { return MeasureSpec.makeMeasureSpec(size, MeasureSpec.EXACTLY); }

        private void measureRows(int wSpec, int hSpec) {
            int w = MeasureSpec.getSize(wSpec), n = getChildCount(), mode = MeasureSpec.getMode(wSpec);
            boolean free = mode == MeasureSpec.UNSPECIFIED;
            stacked = false;
            int sum = 0, tall = 0;
            int[] nat = new int[n];
            for (int i = 0; i < n; i++) {
                View v = getChildAt(i);
                v.measure(free ? MeasureSpec.UNSPECIFIED : MeasureSpec.makeMeasureSpec(w, MeasureSpec.AT_MOST), exactly(v.getLayoutParams().height));
                sum += nat[i] = v.getMeasuredWidth();
                tall = Math.max(tall, v.getMeasuredHeight());
            }
            if (oneRow()) {
                int gaps = gap * Math.max(0, n - 1);
                if (free || sum <= w - gaps) {
                    setMeasuredDimension(mode == MeasureSpec.EXACTLY ? w : sum + gaps, tall);
                    return;
                }
                int[] even = evenWidths(w - gaps);
                int total = gaps;
                for (int i = 0; i < n; i++) {
                    int cw = even != null ? even[i] : (int) ((long) nat[i] * Math.max(0, w - gaps) / sum);
                    getChildAt(i).measure(exactly(cw), exactly(getChildAt(i).getLayoutParams().height));
                    total += cw;
                }
                if (!cut()) {
                    setMeasuredDimension(mode == MeasureSpec.EXACTLY ? w : Math.min(total, w), tall);
                    return;
                }
                stacked = true;
                stack(nat, w);
                return;
            }
            int x = 0, rowH = 0, h = 0;
            for (int i = 0; i < n; i++) {
                View v = getChildAt(i);
                if (!free && x > 0 && x + gap + nat[i] > w) {
                    h += rowH + gap;
                    x = 0;
                    rowH = 0;
                }
                x += (x > 0 ? gap : 0) + nat[i];
                rowH = Math.max(rowH, v.getMeasuredHeight());
            }
            setMeasuredDimension(free ? x : w, h + rowH);
        }

        private void stack(int[] nat, int w) {
            int n = nat.length, high = 0;
            float[] text = new float[n], pad = new float[n];
            for (int i = 0; i < n; i++) {
                TextView t = button(i);
                pad[i] = t.getCompoundPaddingLeft() + t.getCompoundPaddingRight();
                text[i] = 2 + textWidth(t, baseSize(t));
            }
            for (int[] row : ButtonGrid.rows(text, pad, ONE_ROW, w, gap)) {
                int gaps = gap * (row[1] - row[0] - 1), wide = gaps, rowH = 0;
                float texts = 0, pads = 0;
                for (int i = row[0]; i < row[1]; i++) {
                    wide += nat[i];
                    texts += text[i];
                    pads += pad[i];
                }
                for (int i = row[0]; i < row[1]; i++) {
                    View v = getChildAt(i);
                    int cw = wide <= w ? nat[i] : (int) (pad[i] + text[i] * (w - gaps - pads) / Math.max(1, texts));
                    v.measure(exactly(cw), exactly(v.getLayoutParams().height));
                    rowH = Math.max(rowH, v.getMeasuredHeight());
                }
                high += (high > 0 ? gap : 0) + rowH;
            }
            setMeasuredDimension(w, high);
        }

        private static float baseSize(TextView t) {
            if (!(t.getTag() instanceof Float)) t.setTag(t.getTextSize());
            return (Float) t.getTag();
        }

        private static float textWidth(TextView t, float size) {
            TextPaint p = new TextPaint(t.getPaint());
            p.setTextSize(size);
            return p.measureText(t.getText().toString());
        }

        private int[] evenWidths(int room) {
            int n = getChildCount();
            float[] text = new float[n];
            int[] pad = new int[n];
            for (int i = 0; i < n; i++) {
                TextView t = button(i);
                text[i] = textWidth(t, baseSize(t));
                pad[i] = t.getCompoundPaddingLeft() + t.getCompoundPaddingRight();
            }
            return DialogLook.widths(text, pad, room);
        }

        private static int room(TextView t) { return t.getMeasuredWidth() - t.getCompoundPaddingLeft() - t.getCompoundPaddingRight() - 1; }

        private float least() { return TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, 12, getResources().getDisplayMetrics()); }

        private boolean cut() {
            for (int i = 0; i < getChildCount(); i++) {
                float base = baseSize(button(i));
                if (textWidth(button(i), base) * Math.min(1, least() / base) > room(button(i))) return true;
            }
            return false;
        }

        private void sameSize() {
            float same = Float.MAX_VALUE, least = least();
            for (int i = 0; i < getChildCount(); i++) {
                TextView t = button(i);
                float base = baseSize(t), size = DialogLook.labelSize(base, room(t), textWidth(t, base), least / base);
                while (size > least && textWidth(t, size) > room(t)) size -= 0.5f;
                same = Math.min(same, size);
            }
            for (int i = 0; i < getChildCount(); i++) {
                TextView t = button(i);
                t.setTextSize(TypedValue.COMPLEX_UNIT_PX, same);
                t.setMaxLines(1);
                t.setEllipsize(android.text.TextUtils.TruncateAt.END);
                t.measure(exactly(t.getMeasuredWidth()), exactly(t.getMeasuredHeight()));
            }
        }

        @Override
        protected void onLayout(boolean changed, int l, int t, int r, int b) {
            int w = r - l, i = 0, y = 0;
            while (i < getChildCount()) {
                int j = i, rowW = 0, rowH = 0;
                while (j < getChildCount()) {
                    int cw = getChildAt(j).getMeasuredWidth();
                    if (j > i && !oneRow() && rowW + gap + cw > w) break;
                    rowW += (j > i ? gap : 0) + cw;
                    rowH = Math.max(rowH, getChildAt(j).getMeasuredHeight());
                    j++;
                }
                int x = centre ? (w - rowW) / 2 : w - rowW;
                for (int k = i; k < j; k++) {
                    View v = getChildAt(k);
                    v.layout(x, y, x + v.getMeasuredWidth(), y + v.getMeasuredHeight());
                    x += v.getMeasuredWidth() + gap;
                }
                y += rowH + gap;
                i = j;
            }
        }
    }

    static final class OutlinedText extends TextView {
        int outline = GREEN_DARK;

        OutlinedText(Context c) { super(c); }

        @Override
        protected void onDraw(Canvas canvas) {
            Layout layout = getLayout();
            if (layout == null) return;
            TextPaint tp = getPaint();
            canvas.save();
            canvas.translate(getCompoundPaddingLeft(), getExtendedPaddingTop() + Math.max(0, getHeight() - getExtendedPaddingTop() - getExtendedPaddingBottom() - layout.getHeight()) / 2f);
            tp.setStyle(Paint.Style.STROKE);
            tp.setStrokeJoin(Paint.Join.ROUND);
            tp.setStrokeWidth(getTextSize() * 0.16f);
            tp.setColor(outline);
            layout.draw(canvas);
            tp.setStyle(Paint.Style.FILL);
            tp.setColor(getCurrentTextColor());
            layout.draw(canvas);
            canvas.restore();
            Drawable left = getCompoundDrawables()[0];
            if (left == null) return;
            canvas.save();
            canvas.translate(getPaddingLeft(), (getHeight() + getPaddingTop() - getPaddingBottom() - left.getBounds().height()) / 2f);
            left.draw(canvas);
            canvas.restore();
        }
    }
}
