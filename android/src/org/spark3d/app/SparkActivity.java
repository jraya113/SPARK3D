package org.spark3d.app;

import android.view.KeyEvent;

import org.qtproject.qt.android.bindings.QtActivity;

/**
 * Qt's activity, but with a back button that never waits.
 *
 * Qt hands the back button to its own thread and makes Android's thread wait for the answer. When Qt opens
 * a window at that moment, its thread waits for Android's thread to make the drawing surface. Then both
 * wait for ever, and the app has to be closed. Here Qt gets a note and Android goes on.
 */
public class SparkActivity extends QtActivity {
    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        return keyCode == KeyEvent.KEYCODE_BACK || super.onKeyDown(keyCode, event);
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        if (keyCode != KeyEvent.KEYCODE_BACK) {
            return super.onKeyUp(keyCode, event);
        }
        if (!event.isCanceled()) {
            try {
                goBack();
            } catch (UnsatisfiedLinkError stillStarting) {
                moveTaskToBack(true);
            }
        }
        return true;
    }

    /** In ui/shell/src/android_back_button.cpp. */
    private static native void goBack();
}
