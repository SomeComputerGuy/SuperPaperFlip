package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.Build;
import android.view.Display;
import android.view.InputDevice;
import android.view.Surface;

/** The sensors of a controller or, without one that has them, of this device: how the game's Remote is held. */
final class Motion implements SensorEventListener {
    private static final int EVERY = 5000;  // microseconds
    private static final float LONGEST = 0.1f;  // seconds between two reports

    private final Context context;
    private SensorManager from;
    private boolean ofController, turns;  // turns: there is a gyroscope
    private final float[] turning = new float[3], felt = {0, 1, 0};
    private long time;

    Motion(Context context) { this.context = context; }

    void start() {
        stop();
        if (!listen(true)) listen(false);  // the acceleration alone is enough for shaking
    }

    private boolean listen(boolean gyroToo) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            for (int id : InputDevice.getDeviceIds()) {
                final InputDevice d = InputDevice.getDevice(id);
                if (Pads.isPad(d) && listen(d.getSensorManager(), gyroToo)) {
                    ofController = true;
                    return true;
                }
            }
        }
        ofController = false;
        return listen(context.getSystemService(SensorManager.class), gyroToo);
    }

    private boolean listen(SensorManager m, boolean gyroToo) {
        final Sensor gyro = m.getDefaultSensor(Sensor.TYPE_GYROSCOPE), acceleration = m.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
        if (acceleration == null || (gyroToo && gyro == null)) return false;
        from = m;
        turns = gyro != null;
        m.registerListener(this, acceleration, EVERY);
        if (turns) m.registerListener(this, gyro, EVERY);
        return true;
    }

    void stop() {
        if (from != null) from.unregisterListener(this);
        from = null;
        time = 0;
        Native.noMotion();
    }

    @Override
    public void onSensorChanged(SensorEvent e) {
        final boolean gyro = e.sensor.getType() == Sensor.TYPE_GYROSCOPE;
        final float[] to = gyro ? turning : felt;
        place(e.values, to);
        final float unit = gyro ? (float) (180 / Math.PI) : 1 / SensorManager.GRAVITY_EARTH;
        for (int i = 0; i < 3; i++) to[i] *= unit;
        if (gyro != turns) return;
        if (time != 0 && e.timestamp > time) Native.setMotion(turns ? turning : null, felt, Math.min((e.timestamp - time) / 1e9f, LONGEST));
        time = e.timestamp;
    }

    /** To the right, up and towards the player. A device's own axes are those of its screen: right, to its upper edge and out of it. */
    private void place(float[] v, float[] to) {
        if (ofController) {
            System.arraycopy(v, 0, to, 0, 3);
            return;
        }
        float right = v[0], above = v[1];
        final Display display = context.getDisplay();
        switch (display == null ? Surface.ROTATION_0 : display.getRotation()) {
            case Surface.ROTATION_90: right = -v[1]; above = v[0]; break;
            case Surface.ROTATION_180: right = -v[0]; above = -v[1]; break;
            case Surface.ROTATION_270: right = v[1]; above = -v[0]; break;
            default: break;
        }
        to[0] = right;
        to[1] = v[2];
        to[2] = -above;
    }

    @Override
    public void onAccuracyChanged(Sensor s, int accuracy) {}
}
