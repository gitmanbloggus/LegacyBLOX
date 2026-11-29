/*
    Multi-touch for Android 2.0+ (API 5): sends every finger to the engine with
    its pointer id. Only used when LegacyBlox.MULTI_TOUCH is true. The API 5
    MotionEvent methods are looked up by reflection (once), because the app is
    compiled against the Android 1.6 (API 4) android.jar, which lacks them.
*/
package org.legacyblox;

import android.opengl.GLSurfaceView;
import android.view.MotionEvent;

import java.lang.reflect.Method;

final class MultiTouch {
    // MotionEvent constants from API 5, spelled out so this compiles against API 4
    private static final int ACTION_POINTER_DOWN = 5;
    private static final int ACTION_POINTER_UP = 6;
    private static final int ACTION_POINTER_INDEX_SHIFT = 8;

    private static Method getPointerCount, getPointerId, getXi, getYi;

    static boolean init() {
        try {
            getPointerCount = MotionEvent.class.getMethod("getPointerCount");
            getPointerId = MotionEvent.class.getMethod("getPointerId", int.class);
            getXi = MotionEvent.class.getMethod("getX", int.class);
            getYi = MotionEvent.class.getMethod("getY", int.class);
            return true;
        } catch (Exception ex) {
            return false;
        }
    }

    private static int count(MotionEvent e) {
        try { return (Integer) getPointerCount.invoke(e); } catch (Exception ex) { return 1; }
    }
    private static int id(MotionEvent e, int i) {
        try { return (Integer) getPointerId.invoke(e, i); } catch (Exception ex) { return i; }
    }
    private static float x(MotionEvent e, int i) {
        try { return (Float) getXi.invoke(e, i); } catch (Exception ex) { return e.getX(); }
    }
    private static float y(MotionEvent e, int i) {
        try { return (Float) getYi.invoke(e, i); } catch (Exception ex) { return e.getY(); }
    }

    static void send(GLSurfaceView view, MotionEvent e) {
        final int action = e.getAction() & 0xff;
        final int index = (e.getAction() & 0xff00) >> ACTION_POINTER_INDEX_SHIFT;
        final int count = count(e);

        if (action == MotionEvent.ACTION_MOVE) {
            final int[] ids = new int[count];
            final float[] xs = new float[count], ys = new float[count];
            for (int i = 0; i < count; i++) {
                ids[i] = id(e, i);
                xs[i] = x(e, i);
                ys[i] = y(e, i);
            }
            view.queueEvent(new Runnable() {
                public void run() {
                    for (int i = 0; i < ids.length; i++) LegacyBlox.nativeTouch(ids[i], 2, xs[i], ys[i]);
                }
            });
            return;
        }
        if (action == MotionEvent.ACTION_CANCEL) {
            // Every finger is gone
            final int[] ids = new int[count];
            final float[] xs = new float[count], ys = new float[count];
            for (int i = 0; i < count; i++) {
                ids[i] = id(e, i);
                xs[i] = x(e, i);
                ys[i] = y(e, i);
            }
            view.queueEvent(new Runnable() {
                public void run() {
                    for (int i = 0; i < ids.length; i++) LegacyBlox.nativeTouch(ids[i], 1, xs[i], ys[i]);
                }
            });
            return;
        }
        final int what;
        if (action == MotionEvent.ACTION_DOWN || action == ACTION_POINTER_DOWN) what = 0;
        else if (action == MotionEvent.ACTION_UP || action == ACTION_POINTER_UP) what = 1;
        else return;
        final int i = (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_UP) ? 0 : index;
        if (i >= count) return;
        final int id = id(e, i);
        final float x = x(e, i), y = y(e, i);
        view.queueEvent(new Runnable() {
            public void run() { LegacyBlox.nativeTouch(id, what, x, y); }
        });
    }
}
