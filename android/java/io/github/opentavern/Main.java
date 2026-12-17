package io.github.opentavern;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.res.AssetFileDescriptor;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.media.AudioManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.RoundedCorner;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import java.io.File;

/** The page the game is shown on. Everything else is in src/main_android.cpp. */
public class Main extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("tavern"); }

    static native void start(String folder, String args, String about, String[] names, int[] fds, long[] from, long[] size);
    static native void surface(Object surface, int w, int h);
    static native void away(boolean yes);
    static native void touch(int what, int id, float x, float y);
    static native boolean key(int code, boolean down);
    static native void axes(float[] v);

    private static Main shown;
    private SurfaceView view;
    private int edge = 0;

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        shown = this;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        view = new SurfaceView(this);
        view.getHolder().setFormat(PixelFormat.OPAQUE);
        view.getHolder().addCallback(this);
        FrameLayout all = new FrameLayout(this);
        all.setBackgroundColor(Color.BLACK);
        all.addView(view, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT, Gravity.CENTER));
        setContentView(all);
        all.setOnApplyWindowInsetsListener((v, i) -> { corners(i); return v.onApplyWindowInsets(i); });

        File dir = getExternalFilesDir(null);
        if (dir == null || !ours(dir)) dir = getFilesDir();
        String[] names = {"tavern.pak", "tavern.rules", "brain.net"};
        int[] fds = new int[names.length];
        long[] from = new long[names.length], size = new long[names.length];
        for (int i = 0; i < names.length; i++) {
            fds[i] = -1;
            try {
                AssetFileDescriptor f = getAssets().openFd(names[i]);
                from[i] = f.getStartOffset(); size[i] = f.getLength();
                fds[i] = f.getParcelFileDescriptor().detachFd();
            } catch (java.io.IOException e) { /* not in this package: looked for in the folder */ }
        }
        Intent in = getIntent();
        String args = in != null && in.getStringExtra("args") != null ? in.getStringExtra("args") : "";
        start(dir.getPath(), args, Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + ", " + Build.SUPPORTED_ABIS[0] + ", " + Runtime.getRuntime().availableProcessors() + " cores", names, fds, from, size);
    }

    private static boolean ours(File dir) {
        dir.mkdirs();
        File t = new File(dir, "try" + System.nanoTime());
        try { return t.createNewFile() && t.delete(); } catch (java.io.IOException e) { return false; }
    }

    /** Round corners of the screen would cut off the map's buttons in the corners: the picture stays a little away from them. */
    private void corners(WindowInsets i) {
        if (Build.VERSION.SDK_INT < 31) return;
        int r = 0;
        for (int c = 0; c < 4; c++) { RoundedCorner q = i.getRoundedCorner(c); if (q != null) r = Math.max(r, q.getRadius()); }
        int e = (int) (r * .3f);
        if (e == edge) return;
        edge = e;
        FrameLayout.LayoutParams p = (FrameLayout.LayoutParams) view.getLayoutParams();
        p.leftMargin = p.rightMargin = e;
        view.setLayoutParams(p);
    }

    private void full() {
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController c = getWindow().getInsetsController();
            if (c == null) return;
            c.hide(WindowInsets.Type.systemBars());
            c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        } else getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
    @Override public void onWindowFocusChanged(boolean has) { super.onWindowFocusChanged(has); if (has) full(); }
    @Override protected void onResume() { super.onResume(); shown = this; full(); away(false); }
    @Override protected void onPause() { away(true); super.onPause(); }
    @Override protected void onDestroy() { if (shown == this) shown = null; super.onDestroy(); }

    @Override public void surfaceCreated(SurfaceHolder h) { }
    @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int hi) { if (w >= hi) surface(h.getSurface(), w, hi); }      // upright only while the phone is turning
    @Override public void surfaceDestroyed(SurfaceHolder h) { surface(null, 0, 0); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float left = view.getLeft(), top = view.getTop();
        int i = e.getActionIndex();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: case MotionEvent.ACTION_POINTER_DOWN: touch(0, e.getPointerId(i), e.getX(i) - left, e.getY(i) - top); break;
            case MotionEvent.ACTION_UP: case MotionEvent.ACTION_POINTER_UP: touch(2, e.getPointerId(i), e.getX(i) - left, e.getY(i) - top); break;
            case MotionEvent.ACTION_MOVE: for (int k = 0; k < e.getPointerCount(); k++) touch(1, e.getPointerId(k), e.getX(k) - left, e.getY(k) - top); break;
            case MotionEvent.ACTION_CANCEL: touch(3, 0, 0, 0); break;
        }
        return true;
    }
    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        int a = e.getAction();
        if ((a == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0 || a == KeyEvent.ACTION_UP) && key(e.getKeyCode(), a == KeyEvent.ACTION_DOWN)) return true;
        return super.dispatchKeyEvent(e);
    }
    @Override public boolean onGenericMotionEvent(MotionEvent e) {
        if (!e.isFromSource(InputDevice.SOURCE_JOYSTICK) || e.getAction() != MotionEvent.ACTION_MOVE) return super.onGenericMotionEvent(e);
        axes(new float[] {e.getAxisValue(MotionEvent.AXIS_X), e.getAxisValue(MotionEvent.AXIS_Y), e.getAxisValue(MotionEvent.AXIS_Z), e.getAxisValue(MotionEvent.AXIS_RZ),
            e.getAxisValue(MotionEvent.AXIS_HAT_X), e.getAxisValue(MotionEvent.AXIS_HAT_Y),
            Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)), Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS))});
        return true;
    }

    /** Called by the game: the player wants to quit. */
    static void leave() {
        Main m = shown;
        if (m == null) { Process.killProcess(Process.myPid()); return; }
        m.runOnUiThread(() -> { m.finishAndRemoveTask(); m.getWindow().getDecorView().postDelayed(() -> Process.killProcess(Process.myPid()), 300); });
    }
    /** Called by the game: it cannot go on. */
    static void sorry(String title, String text) {
        Main m = shown;
        if (m == null) { Process.killProcess(Process.myPid()); return; }
        m.runOnUiThread(() -> new AlertDialog.Builder(m, android.R.style.Theme_DeviceDefault_Dialog_Alert).setTitle(title).setMessage(text).setCancelable(false).setPositiveButton("退出", (d, w) -> leave()).show());
    }
}
