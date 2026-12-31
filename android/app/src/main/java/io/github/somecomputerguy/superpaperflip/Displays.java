package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.view.Display;

/** The displays beside the one the app is on. */
final class Displays {
    /** What this device is while a TV is connected; TV_COPY: Android shows the same picture on both. */
    static final int IN_HAND = 0, TV_COPY = 1, PUT_DOWN = 2;
    private static final int EXTERNAL = 2, WIFI = 3;  // Display.getType()

    private Displays() {}

    static boolean tv(Display d) {
        if (d == null || d.getDisplayId() == Display.DEFAULT_DISPLAY) return false;
        // the lower screen of some handhelds says that it is an external one; its maker is Qualcomm
        if (Build.VERSION.SDK_INT >= 31 && d.getDeviceProductInfo() != null && "QCM".equals(d.getDeviceProductInfo().getManufacturerPnpId())) return false;
        try {
            int type = (Integer) Display.class.getMethod("getType").invoke(d);
            return type == EXTERNAL || type == WIFI;
        } catch (ReflectiveOperationException | RuntimeException e) {
            return false;
        }
    }

    /** the TV, or the second screen of a handheld; null: there is none */
    static Display other(Context c, int here, boolean tv) {
        Display pick = null;
        for (Display d : c.getSystemService(DisplayManager.class).getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION))
            if (d.getDisplayId() != here && d.isValid() && tv(d) == tv && !(tv && d.getState() == Display.STATE_OFF) && (pick == null || d.getDisplayId() < pick.getDisplayId())) pick = d;
        return pick;
    }
}
