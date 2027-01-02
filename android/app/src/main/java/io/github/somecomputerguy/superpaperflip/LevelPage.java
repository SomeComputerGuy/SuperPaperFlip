package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.Bundle;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityManager;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeProvider;
import android.widget.Button;
import android.widget.TextView;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/** The page of a level on the second screen: draws what runtime/src/hud/page.h says, and hands it the finger. */
final class LevelPage extends View {
    private static final int KIND = 0, X = 1, Y = 2, W = 3, H = 4, ALPHA = 5, COLOUR = 6, WHICH = 7, SIZE = 8, ALIGN = 9, COUNT = 10;  // of a piece
    private static final int PICTURE = 0, PLATE = 1, TEXT = 2, WORDS = 3, PARAGRAPH = 4, FIELD = 5, END = 6, LABEL = 7, NAMED_LABEL = 8;  // Piece::Kind
    private static final int[] WORD = {R.string.page_hp, R.string.page_score, R.string.page_coins, R.string.page_pixls, R.string.page_items, R.string.page_game_menu, R.string.page_settings,
            R.string.page_tap_again, R.string.page_close, R.string.page_what_next, R.string.page_people, R.string.page_shops, R.string.page_things, R.string.page_save, R.string.page_places,
            R.string.page_cards, R.string.page_shown, R.string.page_hidden, R.string.page_room_map, R.string.page_level_map,
            R.string.page_guide, R.string.page_key_here, R.string.page_key_letter, R.string.page_key_story, R.string.page_key_pale, R.string.page_key_lands, R.string.page_key_half, R.string.page_key_things,
            R.string.page_key_places, R.string.page_key_cards, R.string.page_key_counts, R.string.page_hand_move, R.string.page_hand_zoom, R.string.page_hand_map, R.string.page_hand_mario, R.string.page_hand_letter,
            R.string.page_hand_row, R.string.page_hand_back, R.string.page_hand_guide,
            R.string.page_mark_chest, R.string.page_mark_item, R.string.page_mark_card, R.string.page_mark_treasure, R.string.page_mark_save, R.string.page_mark_heal, R.string.page_mark_shop, R.string.page_mark_inn, R.string.page_mark_fortune,
            R.string.page_mark_card_shop, R.string.page_mark_cook, R.string.page_mark_bar, R.string.page_mark_person, R.string.page_mark_lock, R.string.page_mark_star, R.string.page_mark_pillar, R.string.page_mark_boss,
            R.string.page_mark_joins, R.string.page_mark_task, R.string.page_mark_secret, R.string.page_mark_chapter, R.string.page_mark_way, R.string.page_mark_use};
    private static final int DOWN = 0, MOVES = 1, UP = 2, LOST = 3;  // hud::Finger
    private static final int[] SOUND = {-1, MenuSounds.CURSOR, MenuSounds.DECIDE, MenuSounds.CANCEL};  // hud::Order::Sound
    private static final int OWN_MENU = 16, FILTERS = 32;
    private static final int INK = 0xFF2A2018;
    private static final int MOST_TEXTS = 2000;
    private static final float SMALLEST = 0.62f, LABEL_EDGE = 0.4f, LABEL_RIM = 0.06f;  // of a text's size: a word that would have to be smaller to fit is broken instead

    private final MainActivity activity;
    private final boolean over;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG), smooth = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Path round = new Path();
    private final RectF place = new RectF();
    private float[] room = new float[Native.PIECE * 256], pieces = new float[0];
    private final Map<Integer, Bitmap> pictures = new HashMap<>();
    private final Map<Integer, String> texts = new HashMap<>();

    LevelPage(Context c, MainActivity activity, boolean over) {
        super(c);
        this.activity = activity;
        this.over = over;
    }

    private int read(float seconds) { return over ? Native.overPieces(wide(), tall(), seconds, room) : Native.secondPieces(wide(), tall(), seconds, room); }

    private int wide() { return getWidth() - getPaddingLeft() - getPaddingRight(); }
    private int tall() { return getHeight() - getPaddingTop() - getPaddingBottom(); }

    /** Nothing of it is under a camera. */
    private void keepClear() {
        WindowInsets all = getRootWindowInsets();
        if (all == null) return;
        Insets cut = all.getInsets(WindowInsets.Type.displayCutout());
        View window = getRootView();
        int[] at = new int[2];
        getLocationInWindow(at);
        int left = Math.max(0, cut.left - at[0]), top = Math.max(0, cut.top - at[1]);
        int right = Math.max(0, at[0] + getWidth() - window.getWidth() + cut.right), bottom = Math.max(0, at[1] + getHeight() - window.getHeight() + cut.bottom);
        if (left != getPaddingLeft() || top != getPaddingTop() || right != getPaddingRight() || bottom != getPaddingBottom()) setPadding(left, top, right, bottom);
    }

    /** It is drawn again only when something of it is new. */
    void show(float seconds) {
        keepClear();
        if (wide() <= 0 || tall() <= 0) return;
        int count = read(seconds);
        if (count * Native.PIECE > room.length) {
            room = new float[count * Native.PIECE * 2];
            count = read(0);
        }
        if (Arrays.equals(room, 0, count * Native.PIECE, pieces, 0, pieces.length)) return;
        pieces = Arrays.copyOf(room, count * Native.PIECE);
        Set<Integer> there = new HashSet<>();
        int[] size = new int[2];
        for (int i = 0; i < count; i++) {
            int kind = (int) room[i * Native.PIECE + KIND], which = (int) room[i * Native.PIECE + WHICH];
            if (kind == TEXT || kind == PARAGRAPH || kind == NAMED_LABEL) known(which);
            if (kind != PICTURE) continue;
            there.add(which);
            if (pictures.containsKey(which)) continue;
            ByteBuffer pixels = Native.secondPicture(i, size);
            Bitmap b = Bitmap.createBitmap(size[0], size[1], Bitmap.Config.ARGB_8888);
            b.copyPixelsFromBuffer(pixels);
            pictures.put(which, b);
        }
        pictures.keySet().retainAll(there);
        spoken.changed();
        invalidate();
    }

    private String known(int which) {
        if (texts.size() > MOST_TEXTS) texts.clear();
        return texts.computeIfAbsent(which, Native::secondText);
    }

    /** hud::Piece::Words */
    private String words(int which) {
        String one = getContext().getString(WORD[which & 255]);
        return which >> 8 == 0 ? one : getContext().getString(R.string.page_switched, one, getContext().getString(WORD[which >> 8]));
    }

    private boolean touching;

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (!isEnabled()) return false;
        int what = e.getActionMasked();
        int now = what == MotionEvent.ACTION_DOWN ? DOWN : what == MotionEvent.ACTION_UP ? UP : what == MotionEvent.ACTION_CANCEL ? LOST
                : what == MotionEvent.ACTION_MOVE || what == MotionEvent.ACTION_POINTER_DOWN || what == MotionEvent.ACTION_POINTER_UP ? MOVES : -1;
        if (now < 0) return true;
        int gone = what == MotionEvent.ACTION_POINTER_UP ? e.getActionIndex() : -1, fingers = 0;
        float x = 0, y = 0, apart = 0;
        for (int i = 0; i < e.getPointerCount(); i++) if (i != gone) { x += e.getX(i); y += e.getY(i); fingers++; }
        x /= fingers;
        y /= fingers;
        for (int i = 0; i < e.getPointerCount(); i++) if (i != gone) apart += (float) Math.hypot(e.getX(i) - x, e.getY(i) - y) / fingers;
        touched(now, x - getPaddingLeft(), y - getPaddingTop(), fingers, apart);
        return true;
    }

    @Override
    public void setEnabled(boolean enabled) {
        super.setEnabled(enabled);
        if (!enabled && touching) touched(LOST, 0, 0, 0, 0);
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent e) {
        if (!isEnabled() || e.getActionMasked() != MotionEvent.ACTION_SCROLL) return super.onGenericMotionEvent(e);
        Native.secondWheel(e.getAxisValue(MotionEvent.AXIS_VSCROLL), e.getX() - getPaddingLeft(), e.getY() - getPaddingTop());
        return true;
    }

    private void touched(int what, float x, float y, int fingers, float apart) {
        touching = what == DOWN || what == MOVES;
        act(Native.secondTouch(what, x, y, fingers, apart));
    }

    void act(int then) {
        int sound = SOUND[then & 15];
        if (sound >= 0) MenuSounds.play(activity, sound);
        if ((then & OWN_MENU) != 0) activity.switchOptions();
        if ((then & FILTERS) != 0) activity.prefs.edit().putInt("page_filters", then >> 8).apply();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        if (!over) canvas.drawColor(Color.BLACK);
        canvas.translate(getPaddingLeft(), getPaddingTop());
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
                text(canvas, known(which), size, (int) pieces[i + ALIGN], letters);
            } else if (kind == WORDS) {
                if (pieces[i + COUNT] > 1) paragraph(canvas, words(which), size, 0, letters);
                else text(canvas, words(which), size, (int) pieces[i + ALIGN], letters);
            } else if (kind == PARAGRAPH) {
                paragraph(canvas, known(which), size, (int) pieces[i + ALIGN], letters);
            } else if (kind == LABEL || kind == NAMED_LABEL) {
                label(canvas, kind == LABEL ? words(which) : known(which), size, pieces[i + COUNT], letters);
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

    private void label(Canvas canvas, String s, float size, float middle, Typeface letters) {
        if (s == null) return;
        int ground = paint.getColor(), ink = (ground & 0xFF000000) | (INK & 0xFFFFFF);
        float high = place.height(), edge = high * LABEL_EDGE, rim = high * LABEL_RIM;
        paint.setTypeface(Lettering.covers(s) ? letters : Typeface.DEFAULT_BOLD);
        paint.setTextSize(size);
        float wide = Math.min(place.width(), paint.measureText(s) + 2 * edge), left = Math.max(place.left, Math.min(middle - wide / 2, place.right - wide));
        place.set(left - rim, place.top - rim, left + wide + rim, place.bottom + rim);
        paint.setColor(ink);
        canvas.drawRoundRect(place, high / 3, high / 3, paint);
        place.inset(rim, rim);
        paint.setColor(ground);
        canvas.drawRoundRect(place, high / 3, high / 3, paint);
        place.inset(edge, 0);
        paint.setColor(ink);
        text(canvas, s, size, 0, letters);
    }

    /** As many lines as it takes, in the middle of `place`, as large as `size` or as fits. */
    private void paragraph(Canvas canvas, String s, float size, int align, Typeface letters) {
        if (s == null) return;
        TextPaint own = new TextPaint(paint);
        own.setTextAlign(Paint.Align.LEFT);  // the layout puts each line where it belongs
        own.setTypeface(Lettering.covers(s) ? letters : Typeface.DEFAULT_BOLD);
        own.setTextSize(size);
        float widest = 1;
        for (String word : s.split("[\\s\u2E80-\uFFFF]+")) widest = Math.max(widest, own.measureText(word));  // in the writings from 0x2E80 on a line may end anywhere
        size *= Math.max(Math.min((place.width() - 1) / widest, 1), SMALLEST);
        StaticLayout lines;
        do {
            own.setTextSize(size);
            lines = StaticLayout.Builder.obtain(s, 0, s.length(), own, (int) place.width()).setAlignment(align < 0 ? Layout.Alignment.ALIGN_NORMAL : Layout.Alignment.ALIGN_CENTER).build();
            size *= 0.95f;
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

    // ---- for who doesn't see it: each button and number is read aloud, and two taps anywhere press the button

    private final Spoken spoken = new Spoken();

    @Override
    public AccessibilityNodeProvider getAccessibilityNodeProvider() { return spoken; }

    @Override
    protected boolean dispatchHoverEvent(MotionEvent e) { return spoken.hover(e) || super.dispatchHoverEvent(e); }

    private final class Spoken extends AccessibilityNodeProvider {
        private static final int ID = 0, LEFT = 1, TOP = 2, WIDE = 3, TALL = 4, WORD_OF = 5, TEXT_OF = 6, STATE = 7, TAPS = 8;  // of hud::Spoken
        private static final int NOTHING = HOST_VIEW_ID;

        private final AccessibilityManager asks = getContext().getSystemService(AccessibilityManager.class);
        private float[] all = new float[Native.SPOKEN * 64];
        private int count;
        private String said = "";
        private int focused = NOTHING, hovered = NOTHING;

        private void read() {
            count = Native.secondSpoken(all);
            if (count * Native.SPOKEN <= all.length) return;
            all = new float[count * Native.SPOKEN * 2];
            count = Native.secondSpoken(all);
        }

        private int find(int id) {
            for (int i = 0; i < count; i++) if (all[i * Native.SPOKEN + ID] == id) return i * Native.SPOKEN;
            return -1;
        }

        private String name(int i) {
            StringBuilder out = new StringBuilder();
            if (all[i + WORD_OF] >= 0) out.append(words((int) all[i + WORD_OF]));
            if (all[i + TEXT_OF] >= 0) out.append(out.length() > 0 ? " " : "").append(known((int) all[i + TEXT_OF]));
            return out.toString();
        }

        void changed() {
            if (!asks.isEnabled()) return;
            read();
            StringBuilder now = new StringBuilder();
            for (int i = 0; i < count; i++) now.append(all[i * Native.SPOKEN + ID]).append(name(i * Native.SPOKEN)).append(all[i * Native.SPOKEN + STATE]);
            if (now.toString().equals(said)) return;
            said = now.toString();
            if (focused != NOTHING && find(focused) < 0) focused = NOTHING;
            AccessibilityEvent e = new AccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
            e.setContentChangeTypes(AccessibilityEvent.CONTENT_CHANGE_TYPE_SUBTREE);
            e.setSource(LevelPage.this);
            e.setPackageName(getContext().getPackageName());
            send(e);
        }

        private void send(AccessibilityEvent e) { if (asks.isEnabled() && getParent() != null) getParent().requestSendAccessibilityEvent(LevelPage.this, e); }

        private void tell(int id, int type) {
            AccessibilityEvent e = new AccessibilityEvent(type);
            e.setSource(LevelPage.this, id);
            e.setPackageName(getContext().getPackageName());
            e.setClassName(Button.class.getName());
            int i = find(id);
            if (i >= 0) e.getText().add(name(i));
            send(e);
        }

        boolean hover(MotionEvent e) {
            if (!asks.isTouchExplorationEnabled()) return false;
            int now = NOTHING;
            if (e.getActionMasked() != MotionEvent.ACTION_HOVER_EXIT) {
                read();
                float x = e.getX() - getPaddingLeft(), y = e.getY() - getPaddingTop();
                for (int i = 0; i < count * Native.SPOKEN; i += Native.SPOKEN)
                    if (x >= all[i + LEFT] && x < all[i + LEFT] + all[i + WIDE] && y >= all[i + TOP] && y < all[i + TOP] + all[i + TALL]) now = (int) all[i + ID];
            }
            if (now == hovered) return true;
            int before = hovered;
            hovered = now;
            if (now != NOTHING) tell(now, AccessibilityEvent.TYPE_VIEW_HOVER_ENTER);
            if (before != NOTHING) tell(before, AccessibilityEvent.TYPE_VIEW_HOVER_EXIT);
            return true;
        }

        @Override
        public AccessibilityNodeInfo createAccessibilityNodeInfo(int id) {
            read();
            if (id == HOST_VIEW_ID) {
                AccessibilityNodeInfo page = new AccessibilityNodeInfo(LevelPage.this);
                onInitializeAccessibilityNodeInfo(page);
                for (int i = 0; i < count; i++) page.addChild(LevelPage.this, (int) all[i * Native.SPOKEN + ID]);
                return page;
            }
            int i = find(id);
            if (i < 0) return null;
            AccessibilityNodeInfo one = new AccessibilityNodeInfo(LevelPage.this, id);
            one.setParent(LevelPage.this);
            one.setPackageName(getContext().getPackageName());
            one.setContentDescription(name(i));
            one.setVisibleToUser(isShown());
            one.setEnabled(true);
            int[] at = new int[2];
            getLocationOnScreen(at);
            Rect place = new Rect((int) all[i + LEFT], (int) all[i + TOP], (int) (all[i + LEFT] + all[i + WIDE]), (int) (all[i + TOP] + all[i + TALL]));
            place.offset(at[0] + getPaddingLeft(), at[1] + getPaddingTop());
            one.setBoundsInScreen(place);
            boolean taps = all[i + TAPS] != 0;
            one.setClassName((taps ? Button.class : TextView.class).getName());
            one.setClickable(taps);
            if (taps) one.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_CLICK);
            if (all[i + STATE] >= 0) {
                one.setCheckable(true);
                one.setChecked(all[i + STATE] > 0);
            }
            one.setAccessibilityFocused(focused == id);
            one.addAction(focused == id ? AccessibilityNodeInfo.AccessibilityAction.ACTION_CLEAR_ACCESSIBILITY_FOCUS : AccessibilityNodeInfo.AccessibilityAction.ACTION_ACCESSIBILITY_FOCUS);
            return one;
        }

        @Override
        public boolean performAction(int id, int action, Bundle with) {
            if (id == HOST_VIEW_ID) return performAccessibilityAction(action, with);
            if (action == AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS) {
                if (focused == id) return false;
                focused = id;
                tell(id, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED);
                return true;
            }
            if (action == AccessibilityNodeInfo.ACTION_CLEAR_ACCESSIBILITY_FOCUS) {
                if (focused != id) return false;
                focused = NOTHING;
                tell(id, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUS_CLEARED);
                return true;
            }
            if (action != AccessibilityNodeInfo.ACTION_CLICK || !isEnabled()) return false;
            read();
            int i = find(id);
            if (i < 0 || all[i + TAPS] == 0) return false;
            float x = all[i + LEFT] + all[i + WIDE] / 2, y = all[i + TOP] + all[i + TALL] / 2;
            touched(DOWN, x, y, 1, 0);
            touched(UP, x, y, 1, 0);
            tell(id, AccessibilityEvent.TYPE_VIEW_CLICKED);
            return true;
        }
    }
}
