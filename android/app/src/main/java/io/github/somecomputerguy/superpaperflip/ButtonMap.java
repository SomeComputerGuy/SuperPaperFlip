package io.github.somecomputerguy.superpaperflip;

import java.util.Arrays;

/**
 * A button or key for each function of the game (InputMapper), 0 for none, as desktop::pad_map::Map on computers. A function without
 * a usual one borrows one from another and gives it back; the others swap theirs, so that each of them has one or waits for the one
 * that it lent.
 */
final class ButtonMap {
    static final int OLDER = 15;  // functions that a saved map has at least

    final int[] code, usual;
    private final int[] lent;  // what the function gets back when its borrower lets go; stored as minus the code in its place

    ButtonMap(int[] usual) {
        this.usual = usual;
        code = usual.clone();
        lent = new int[usual.length];
    }

    private ButtonMap(ButtonMap m) {
        usual = m.usual;
        code = m.code.clone();
        lent = m.lent.clone();
    }

    int owner(int wanted) {
        for (int i = 0; wanted != 0 && i < code.length; i++) if (code[i] == wanted) return i;
        return -1;
    }

    private boolean borrows(int i) { return i >= 0 && usual[i] == 0; }

    private void giveBack(int i) {
        final int back = code[i];
        code[i] = 0;
        for (int j = 0; back != 0 && j < lent.length; j++)
            if (lent[j] == back) {
                lent[j] = 0;
                code[j] = back;
                return;
            }
    }

    void assign(int i, int to) {
        final int had = owner(to);
        if (borrows(i)) giveBack(i);
        if (borrows(had)) giveBack(had);
        if (had == i) return;
        final int owner = owner(to);
        if (owner >= 0) {
            code[owner] = code[i];
            lent[owner] = borrows(i) ? to : lent[i];
        }
        code[i] = to;
        lent[i] = 0;
    }

    ButtonMap after(int i, int to) {
        final ButtonMap m = new ButtonMap(this);
        m.assign(i, to);
        return m;
    }

    /** the function that assign() would leave without one; -1: none */
    int loses(int i, int to) {
        final ButtonMap after = after(i, to);
        for (int j = 0; j < code.length; j++) if (j != i && code[j] != 0 && after.code[j] == 0) return j;
        return -1;
    }

    boolean opensSettings() { return code[InputMapper.OPTIONS] != 0 || code[InputMapper.OPTIONS_TOO] != 0; }

    /** After assign() none would open the settings any more, but one does now: owner(to). That is not done. */
    boolean shutsSettings(int i, int to) { return opensSettings() && !after(i, to).opensSettings(); }

    /** what function i waits for while another one has it; 0: nothing */
    int waits(int i) { return lent[i]; }

    void set(int[] to) {
        System.arraycopy(to, 0, code, 0, code.length);
        Arrays.fill(lent, 0);
    }

    private static final int[] FACES = {InputMapper.JUMP, InputMapper.PIXL, InputMapper.FLIP, InputMapper.QUICK};

    /** The four on the right as they are in `faces`. The player's other changes and shortcuts stay; what had one of the four gets the
     *  one that was there before. */
    void setFaces(int[] faces) {
        final int[] before = code.clone();
        for (int i = 0; i < code.length; i++) if (borrows(i) && code[i] != 0) assign(i, code[i]);  // gives it back
        for (int f : FACES) assign(f, faces[f]);
        borrow(InputMapper.OPTIONS_TOO, before);  // first: with it another one may have the button of OPTIONS
        for (int i = 0; i < code.length; i++) if (i != InputMapper.OPTIONS_TOO) borrow(i, before);
    }

    private void borrow(int i, int[] before) { if (borrows(i) && before[i] != 0 && !shutsSettings(i, before[i])) assign(i, before[i]); }

    boolean isUsual() { return Arrays.equals(code, usual); }

    String stored() {
        final StringBuilder b = new StringBuilder();
        for (int i = 0; i < code.length; i++) b.append(i == 0 ? "" : ",").append(lent[i] != 0 ? -lent[i] : code[i]);
        return b.toString();
    }

    /** false: it is empty or damaged, and nothing was changed */
    boolean load(String s) {
        final String[] f = s.split(",");
        if (f.length < OLDER || f.length > code.length) return false;
        final int[] all = new int[code.length];
        try {
            for (int i = 0; i < f.length; i++) all[i] = Integer.parseInt(f[i].trim());
        } catch (NumberFormatException e) {
            return false;
        }
        for (int i = 0; i < all.length; i++) {
            code[i] = Math.max(0, all[i]);
            lent[i] = Math.max(0, -all[i]);
        }
        for (int i = f.length; i < code.length; i++) {
            boolean free = owner(usual[i]) < 0;
            for (int l : lent) free &= l != usual[i];
            if (free) code[i] = usual[i];
        }
        return true;
    }
}
