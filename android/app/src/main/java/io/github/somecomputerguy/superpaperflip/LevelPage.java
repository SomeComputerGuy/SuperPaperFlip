package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.view.MotionEvent;
import android.view.View;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/** The page of a level on the second screen: draws what runtime/src/hud/page.h says, and hands it the finger. */
final class LevelPage extends View {
    private static final int KIND = 0, X = 1, Y = 2, W = 3, H = 4, ALPHA = 5, COLOUR = 6, WHICH = 7, SIZE = 8, ALIGN = 9, COUNT = 10;  // of a piece
    private static final int PICTURE = 0, PLATE = 1, TEXT = 2, WORDS = 3, PARAGRAPH = 4, SETTINGS = 5, FIELD = 6, END = 7;  // Piece::Kind
    private static final int[] WORD = {R.string.page_hp, R.string.page_score, R.string.page_coins, R.string.page_pixls, R.string.page_items, R.string.page_game_menu, R.string.page_settings,
            R.string.page_tap_again, R.string.page_close, R.string.page_what_next};  // hud::Word
    private static final int DOWN = 0, MOVES = 1, UP = 2, LOST = 3;  // hud::Finger
    private static final int[] SOUND = {-1, MenuSounds.CURSOR, MenuSounds.DECIDE, MenuSounds.CANCEL};  // hud::Order::Sound
    private static final int OWN_MENU = 16, FILTERS = 32;
    private static final int INK = 0xFF2A2018;
    private static final int MOST_TEXTS = 2000;

    private final MainActivity activity;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG), smooth = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Path round = new Path();
    private final RectF place = new RectF();
    private float[] room = new float[Native.PIECE * 256], pieces = new float[0];
    private final Map<Integer, Bitmap> pictures = new HashMap<>();
    private final Map<Integer, String> texts = new HashMap<>();
    private Bitmap settings;

    LevelPage(Context c, MainActivity activity) {
        super(c);
        this.activity = activity;
    }

    /** It is drawn again only when something of it is new. */
    void show(float seconds) {
        if (getWidth() == 0 || getHeight() == 0) return;
        int count = Native.secondPieces(getWidth(), getHeight(), seconds, room);
        if (count * Native.PIECE > room.length) {
            room = new float[count * Native.PIECE * 2];
            count = Native.secondPieces(getWidth(), getHeight(), 0, room);
        }
        Set<Integer> there = new HashSet<>();
        int[] size = new int[2];
        for (int i = 0; i < count; i++) {
            int kind = (int) room[i * Native.PIECE + KIND], which = (int) room[i * Native.PIECE + WHICH];
            if ((kind == TEXT || kind == PARAGRAPH) && !texts.containsKey(which)) {
                if (texts.size() > MOST_TEXTS) texts.clear();
                texts.put(which, Native.secondText(which));
            }
            if (kind != PICTURE) continue;
            there.add(which);
            if (pictures.containsKey(which)) continue;
            ByteBuffer pixels = Native.secondPicture(i, size);
            Bitmap b = Bitmap.createBitmap(size[0], size[1], Bitmap.Config.ARGB_8888);
            b.copyPixelsFromBuffer(pixels);
            pictures.put(which, b);
        }
        pictures.keySet().retainAll(there);
        if (Arrays.equals(room, 0, count * Native.PIECE, pieces, 0, pieces.length)) return;
        pieces = Arrays.copyOf(room, count * Native.PIECE);
        invalidate();
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        int what = e.getActionMasked();
        int now = what == MotionEvent.ACTION_DOWN ? DOWN : what == MotionEvent.ACTION_MOVE ? MOVES : what == MotionEvent.ACTION_UP ? UP
                : what == MotionEvent.ACTION_CANCEL || what == MotionEvent.ACTION_POINTER_DOWN ? LOST : -1;  // a second finger ends it
        if (now < 0) return true;
        int then = Native.secondTouch(now, e.getX(), e.getY());
        int sound = SOUND[then & 15];
        if (sound >= 0) MenuSounds.play(activity, sound);
        if ((then & OWN_MENU) != 0) activity.openOptions();
        if ((then & FILTERS) != 0) activity.prefs.edit().putInt("page_filters", then >> 8).apply();
        return true;
    }

    @Override
    protected void onDraw(Canvas canvas) {
        Typeface letters = Lettering.ready(getContext()) ? Lettering.face() : Typeface.DEFAULT_BOLD;
        for (int i = 0; i < pieces.length; i += Native.PIECE) {
            int kind = (int) pieces[i + KIND], which = (int) pieces[i + WHICH], alpha = Math.round(255 * pieces[i + ALPHA]);
            float size = pieces[i + SIZE];
            place.set(pieces[i + X], pieces[i + Y], pieces[i + X] + pieces[i + W], pieces[i + Y] + pieces[i + H]);
            paint.setColor(0xFF000000 | (int) pieces[i + COLOUR]);
            paint.setAlpha(alpha);
            smooth.setAlpha(alpha);
            if (kind == PICTURE) {
                Bitmap b = pictures.get(which);
                if (b != null) canvas.drawBitmap(b, null, place, smooth);
                if (pieces[i + COUNT] > 1) count(canvas, String.valueOf((int) pieces[i + COUNT]), letters);
            } else if (kind == PLATE) {
                canvas.drawRoundRect(place, size, size, paint);
            } else if (kind == TEXT) {
                text(canvas, texts.get(which), size, (int) pieces[i + ALIGN], letters);
            } else if (kind == WORDS) {
                text(canvas, getContext().getString(WORD[which]), size, (int) pieces[i + ALIGN], letters);
            } else if (kind == PARAGRAPH) {
                paragraph(canvas, texts.get(which), size, letters);
            } else if (kind == SETTINGS) {
                if (settings == null) settings = BitmapFactory.decodeResource(getResources(), R.drawable.ctl_menu_overlay);
                place.inset(0, (place.height() - place.width() * settings.getHeight() / settings.getWidth()) / 2);
                canvas.drawBitmap(settings, null, place, smooth);
            } else if (kind == FIELD) {
                canvas.save();
                round.reset();
                round.addRoundRect(place, size, size, Path.Direction.CW);
                canvas.clipPath(round);
                canvas.drawRect(place, paint);
            } else if (kind == END) {
                canvas.restore();
            }
        }
    }

    /** One line in `place`, as large as `size` or as fits. */
    private void text(Canvas canvas, String s, float size, int align, Typeface letters) {
        if (s == null) return;
        paint.setTypeface(Lettering.covers(s) ? letters : Typeface.DEFAULT_BOLD);
        paint.setTextSize(size);
        float wide = paint.measureText(s);
        if (wide > place.width()) paint.setTextSize(size * place.width() / wide);
        paint.setTextAlign(align < 0 ? Paint.Align.LEFT : align > 0 ? Paint.Align.RIGHT : Paint.Align.CENTER);
        canvas.drawText(s, align < 0 ? place.left : align > 0 ? place.right : place.centerX(), place.centerY() - (paint.ascent() + paint.descent()) / 2, paint);
    }

    /** As many lines as it takes, in the middle of `place`, as large as `size` or as fits. */
    private void paragraph(Canvas canvas, String s, float size, Typeface letters) {
        if (s == null) return;
        TextPaint own = new TextPaint(paint);
        own.setTextAlign(Paint.Align.LEFT);  // the layout puts each line in the middle
        own.setTypeface(Lettering.covers(s) ? letters : Typeface.DEFAULT_BOLD);
        StaticLayout lines;
        do {
            own.setTextSize(size);
            lines = StaticLayout.Builder.obtain(s, 0, s.length(), own, (int) place.width()).setAlignment(Layout.Alignment.ALIGN_CENTER).setLineSpacing(0, 1.15f).build();
            size *= 0.92f;
        } while (lines.getHeight() > place.height() && size > 8);
        canvas.save();
        canvas.translate(place.left, place.centerY() - lines.getHeight() / 2f);
        lines.draw(canvas);
        canvas.restore();
    }

    /** How many a sign stands for, at its lower right corner */
    private void count(Canvas canvas, String many, Typeface letters) {
        float size = place.height() * 0.63f;
        paint.setTypeface(letters);
        paint.setTextSize(size);
        paint.setTextAlign(Paint.Align.CENTER);
        float y = place.bottom - size * 0.24f - (paint.ascent() + paint.descent()) / 2;
        int alpha = paint.getAlpha();
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(size * 0.24f);
        paint.setColor(INK);
        paint.setAlpha(alpha);
        canvas.drawText(many, place.right, y, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(Color.WHITE);
        paint.setAlpha(alpha);
        canvas.drawText(many, place.right, y, paint);
    }
}
