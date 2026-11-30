package org.libsdl.app;

import android.app.Presentation;
import android.content.Context;
import android.content.SharedPreferences;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Display;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;

/**
 * The actual game screen (SDL). Started by PermissionActivity once file access is granted.
 *
 * On devices with a second screen (Retroid Pocket Duo, and any other device or external display
 * Android offers for presentations) it also shows a live minimap and the current item there.
 * The picture is drawn by the game itself (sdl/i_dualscreen.c) into the Surface given below.
 * Tapping the second screen switches between the whole-track view and the bird's-eye radar view.
 */
public class KartActivity extends SDLActivity implements DisplayManager.DisplayListener {
    private static final String TAG = "SRB2Kart-2ndScreen";

    static native void nativeSetSecondSurface(Surface surface);
    static native void nativeSetSecondMode(int mode);

    private DisplayManager displayManager;
    private SecondScreen secondScreen;
    private boolean started;
    private int viewMode;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        viewMode = getPreferences(Context.MODE_PRIVATE).getInt("second_screen_view", 0);
        displayManager = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
        if (displayManager != null)
            displayManager.registerDisplayListener(this, new Handler(Looper.getMainLooper()));
    }

    @Override
    protected void onStart() {
        super.onStart();
        started = true;
        updateSecondScreen();
    }

    @Override
    protected void onResume() {
        super.onResume();
        updateSecondScreen();
    }

    @Override
    protected void onStop() {
        started = false;
        closeSecondScreen();
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        if (displayManager != null)
            displayManager.unregisterDisplayListener(this);
        closeSecondScreen();
        super.onDestroy();
    }

    @Override public void onDisplayAdded(int displayId) { updateSecondScreen(); }
    @Override public void onDisplayRemoved(int displayId) { updateSecondScreen(); }
    @Override public void onDisplayChanged(int displayId) { }

    /** The display to use as the second screen: one meant for presentations, other than ours. */
    private Display findSecondDisplay() {
        if (displayManager == null)
            return null;
        int ours = Display.DEFAULT_DISPLAY;
        try {
            ours = getWindowManager().getDefaultDisplay().getDisplayId();
        } catch (Exception ignored) {
        }
        for (Display d : displayManager.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)) {
            if (d.getDisplayId() != ours && d.isValid())
                return d;
        }
        return null;
    }

    private void updateSecondScreen() {
        if (!started || isFinishing())
            return;
        Display d = findSecondDisplay();
        if (secondScreen != null && (d == null || secondScreen.getDisplay().getDisplayId() != d.getDisplayId()))
            closeSecondScreen();
        if (d == null || secondScreen != null)
            return;
        try {
            secondScreen = new SecondScreen(this, d);
            secondScreen.show();
            Log.i(TAG, "showing the minimap on display " + d.getDisplayId() + " (" + d.getName() + ")");
        } catch (Exception e) {   // e.g. WindowManager.InvalidDisplayException
            Log.w(TAG, "could not use the second screen", e);
            secondScreen = null;
        }
    }

    private void closeSecondScreen() {
        if (secondScreen == null)
            return;
        try {
            secondScreen.dismiss();
        } catch (Exception ignored) {
        }
        secondScreen = null;
        setNativeSurface(null);
    }

    private static void setNativeSurface(Surface s) {
        try {
            nativeSetSecondSurface(s);
        } catch (UnsatisfiedLinkError ignored) {   // the game library did not load
        }
    }

    private void toggleView() {
        viewMode = viewMode == 0 ? 1 : 0;
        getPreferences(Context.MODE_PRIVATE).edit().putInt("second_screen_view", viewMode).apply();
        try {
            nativeSetSecondMode(viewMode);
        } catch (UnsatisfiedLinkError ignored) {
        }
    }

    /** The window on the second display: one SurfaceView, filled by the game. */
    private class SecondScreen extends Presentation implements SurfaceHolder.Callback {
        SecondScreen(Context ctx, Display display) {
            super(ctx, display);
        }

        @Override
        protected void onCreate(Bundle savedInstanceState) {
            super.onCreate(savedInstanceState);
            // never take the keyboard/gamepad focus away from the game on the main screen
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                    | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            SurfaceView view = new SurfaceView(getContext());
            view.getHolder().addCallback(this);
            view.setOnTouchListener(new View.OnTouchListener() {
                @Override
                public boolean onTouch(View v, MotionEvent e) {
                    if (e.getActionMasked() == MotionEvent.ACTION_UP)
                        toggleView();
                    return true;
                }
            });
            setContentView(view);
        }

        @Override
        public void surfaceCreated(SurfaceHolder holder) {
        }

        @Override
        public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            try {
                nativeSetSecondMode(viewMode);
            } catch (UnsatisfiedLinkError ignored) {
            }
            setNativeSurface(holder.getSurface());
        }

        @Override
        public void surfaceDestroyed(SurfaceHolder holder) {
            setNativeSurface(null);   // waits until the game has finished drawing into it
        }
    }
}
