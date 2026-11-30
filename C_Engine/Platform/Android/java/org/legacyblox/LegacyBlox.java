/*
    OpenBLOX for Android 1.6+ (API 4): the Java half.

    Owns the window: a full-screen, landscape GLSurfaceView whose renderer
    calls the native engine once per frame. Touches and keys are queued onto
    the GL thread so the engine only ever runs on one thread. Only APIs from
    Android 1.6 are used.
*/
package org.legacyblox;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.media.AudioManager;
import android.net.Uri;
import android.opengl.GLSurfaceView;
import android.os.Bundle;
import android.os.Environment;
import android.util.DisplayMetrics;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Window;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;

import javax.microedition.khronos.egl.EGL10;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.egl.EGLDisplay;
import javax.microedition.khronos.opengles.GL10;

public class LegacyBlox extends Activity {
    static {
        System.loadLibrary("legacyblox");
    }

    static native void nativeSurfaceCreated(String baseDir, String filesDir, String contentDir);
    static native void nativeResize(int width, int height);
    static native boolean nativeFrame();
    static native void nativeKey(int keyCode, boolean down);
    static native void nativeChar(int c);
    static native void nativeTouch(int pointerId, int action, float x, float y);
    static native void nativePause();
    static native void nativeDevice(float inches);
    static native boolean nativeWantsKeyboard();

    // Multi-touch arrived in Android 2.0 (API 5). The calls are in MultiTouch,
    // which only uses them on 2.0 and newer, so Android 1.6 never sees them.
    static final boolean MULTI_TOUCH = android.os.Build.VERSION.SDK_INT >= 5 && MultiTouch.init();

    private GLSurfaceView view;
    private Sound sound;
    private boolean keyboardShown;      // touched on the GL thread only

    // Show or hide the on-screen keyboard as the game asks (typing a chat message).
    private void showKeyboard(final boolean show) {
        runOnUiThread(new Runnable() {
            public void run() {
                InputMethodManager input = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                if (show) {
                    view.requestFocus();
                    input.showSoftInput(view, InputMethodManager.SHOW_FORCED);
                } else {
                    input.hideSoftInputFromWindow(view.getWindowToken(), 0);
                }
            }
        });
    }

    // legacyblox/places on the storage, where places go
    private void makeFolders(File base) {
        File places = new File(base, "places");
        places.mkdirs();
        File note = new File(places, "Put places here.txt");
        if (!places.isDirectory() || note.exists()) return;     // (no storage just now, or made before)
        try {
            OutputStream out = new FileOutputStream(note);
            try {
                out.write("Copy .rbxl and .rbxlx place files into this folder.\r\n".getBytes());
            } finally {
                out.close();
            }
            // so that a computer connected by USB sees the new folder
            sendBroadcast(new Intent(Intent.ACTION_MEDIA_SCANNER_SCAN_FILE, Uri.fromFile(note)));
        } catch (IOException ignored) { }
    }

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON,
                             WindowManager.LayoutParams.FLAG_FULLSCREEN | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        final String baseDir = Environment.getExternalStorageDirectory().getAbsolutePath() + "/legacyblox";
        final String filesDir = getFilesDir().getAbsolutePath();
        makeFolders(new File(baseDir));

        view = new GLSurfaceView(this) {
            @Override
            public boolean onTouchEvent(final MotionEvent e) {
                final int action = e.getAction() & 0xff;
                if (MULTI_TOUCH) {
                    // Android 2.0+: every finger, with its pointer id
                    MultiTouch.send(this, e);
                } else {
                    final float x = e.getX(), y = e.getY();
                    if (action != MotionEvent.ACTION_DOWN && action != MotionEvent.ACTION_UP &&
                        action != MotionEvent.ACTION_MOVE && action != MotionEvent.ACTION_CANCEL) return true;
                    queueEvent(new Runnable() {
                        public void run() { nativeTouch(0, action == MotionEvent.ACTION_CANCEL ? 1 : action, x, y); }
                    });
                }
                // Don't flood the GL thread with moves on older, slower phones.
                if (action == MotionEvent.ACTION_MOVE) {
                    try { Thread.sleep(8); } catch (InterruptedException ignored) { }
                }
                return true;
            }
        };
        view.setFocusableInTouchMode(true);
        view.setEGLConfigChooser(new HardwareConfigChooser());
        view.setRenderer(new GLSurfaceView.Renderer() {
            public void onSurfaceCreated(GL10 gl, EGLConfig config) {
                // The app's own content, or else a folder copied to the storage
                String content = Content.unpack(LegacyBlox.this);
                nativeSurfaceCreated(baseDir, filesDir, content != null ? content : baseDir + "/content");
                DisplayMetrics m = new DisplayMetrics();
                getWindowManager().getDefaultDisplay().getMetrics(m);
                float w = m.widthPixels / m.xdpi, h = m.heightPixels / m.ydpi;
                nativeDevice((float) Math.sqrt(w * w + h * h));
            }
            public void onSurfaceChanged(GL10 gl, int width, int height) {
                nativeResize(width, height);
            }
            public void onDrawFrame(GL10 gl) {
                boolean quit = nativeFrame();
                boolean wants = nativeWantsKeyboard();
                if (wants != keyboardShown) {
                    keyboardShown = wants;
                    showKeyboard(wants);
                }
                if (quit) {
                    runOnUiThread(new Runnable() {
                        public void run() { finish(); }
                    });
                }
            }
        });
        setContentView(view);
    }

    /*
        GLSurfaceView's default chooser can land on a config of Android's
        software renderer (PixelFlinger) even when the phone has a GPU driver.
        Pick RGB565 with a 16-bit depth buffer, preferring configs that are not
        marked slow (the software ones are).
    */
    static class HardwareConfigChooser implements GLSurfaceView.EGLConfigChooser {
        public EGLConfig chooseConfig(EGL10 egl, EGLDisplay display) {
            int[] attrs = { EGL10.EGL_RED_SIZE, 5, EGL10.EGL_GREEN_SIZE, 6, EGL10.EGL_BLUE_SIZE, 5,
                            EGL10.EGL_DEPTH_SIZE, 16, EGL10.EGL_NONE };
            int[] count = new int[1];
            egl.eglChooseConfig(display, attrs, null, 0, count);
            EGLConfig[] configs = new EGLConfig[count[0]];
            egl.eglChooseConfig(display, attrs, configs, configs.length, count);
            EGLConfig best = null;
            int bestScore = -1;
            int[] v = new int[1];
            for (EGLConfig c : configs) {
                int score = 0;
                egl.eglGetConfigAttrib(display, c, EGL10.EGL_CONFIG_CAVEAT, v);
                if (v[0] != EGL10.EGL_SLOW_CONFIG) score += 4;
                egl.eglGetConfigAttrib(display, c, EGL10.EGL_RED_SIZE, v);
                int r = v[0];
                egl.eglGetConfigAttrib(display, c, EGL10.EGL_GREEN_SIZE, v);
                int g = v[0];
                egl.eglGetConfigAttrib(display, c, EGL10.EGL_BLUE_SIZE, v);
                if (r == 5 && g == 6 && v[0] == 5) score += 2;       // matches the screen exactly
                egl.eglGetConfigAttrib(display, c, EGL10.EGL_DEPTH_SIZE, v);
                if (v[0] == 16) score += 1;
                if (score > bestScore) { bestScore = score; best = c; }
            }
            return best;
        }
    }

    private boolean key(final int code, final KeyEvent e, final boolean down) {
        final int ch = down ? e.getUnicodeChar() : 0;
        view.queueEvent(new Runnable() {
            public void run() {
                nativeKey(code, down);
                if (ch > 0) nativeChar(ch);
            }
        });
        return true;
    }

    @Override
    public boolean onKeyDown(int code, KeyEvent e) {
        // Volume keys keep working as usual
        if (code == KeyEvent.KEYCODE_VOLUME_UP || code == KeyEvent.KEYCODE_VOLUME_DOWN) return super.onKeyDown(code, e);
        if (e.getRepeatCount() > 0) return true;      // held keys: the press is enough
        return key(code, e, true);
    }

    @Override
    public boolean onKeyUp(int code, KeyEvent e) {
        if (code == KeyEvent.KEYCODE_VOLUME_UP || code == KeyEvent.KEYCODE_VOLUME_DOWN) return super.onKeyUp(code, e);
        return key(code, e, false);
    }

    @Override
    protected void onPause() {
        super.onPause();
        if (sound != null) {
            sound.finishPlaying();
            sound = null;
        }
        view.queueEvent(new Runnable() {
            public void run() { nativePause(); }
        });
        view.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        setVolumeControlStream(AudioManager.STREAM_MUSIC);      // the volume keys set the game's sound
        sound = new Sound();
        sound.start();
        view.onResume();
    }
}
