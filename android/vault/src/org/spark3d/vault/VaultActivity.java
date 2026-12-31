package org.spark3d.vault;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.ColorDrawable;
import android.net.Uri;
import android.view.Window;

import androidx.core.content.FileProvider;

import org.spark3d.app.SparkActivity;

import java.io.File;

/** The window of Spark Vault, and how it hands files to other apps. */
public class VaultActivity extends SparkActivity {
    private Integer barColor;

    /**
     * Gives the bars of the system the color of Spark Vault, which can be dark while Android is light. Their signs follow
     * Spark Vault too. Called from ui/vault_app/src/colors.cpp.
     */
    public static void colorBars(Context context, int color) {
        VaultActivity activity = (VaultActivity) context;
        activity.runOnUiThread(() -> activity.keepBars(color));
    }

    /** Qt gives the bars the color of Android's theme again, such as when the user changes that. So this looks before each picture. */
    private void keepBars(int color) {
        boolean isFirst = barColor == null;
        barColor = color;
        getWindow().setBackgroundDrawable(new ColorDrawable(color)); // Lies behind the bars since Android 15
        fitBars();
        if (isFirst) {
            getWindow().getDecorView().getViewTreeObserver().addOnPreDrawListener(() -> {
                fitBars();
                return true;
            });
        }
    }

    @SuppressWarnings("deprecation") // Does nothing since Android 15
    private void fitBars() {
        Window window = getWindow();
        if (window.getStatusBarColor() != barColor) {
            window.setStatusBarColor(barColor);
        }
        if (window.getNavigationBarColor() != barColor) {
            window.setNavigationBarColor(barColor);
        }
    }

    /**
     * Opens a file of this app in the app with the given name, which may use this file and no other one. Called from
     * ui/vault_app/src/android_main.cpp. Returns false when that app is not on this device.
     */
    public static boolean open(Context context, String app, String path, boolean canChange) {
        Uri file = FileProvider.getUriForFile(context, context.getPackageName() + ".files", new File(path));
        int may = Intent.FLAG_GRANT_READ_URI_PERMISSION | (canChange ? Intent.FLAG_GRANT_WRITE_URI_PERMISSION : 0);
        Intent intent = new Intent(Intent.ACTION_VIEW)
            .setDataAndType(file, "application/octet-stream")
            .setPackage(app)
            .addFlags(may | Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            context.startActivity(intent);
            return true;
        } catch (ActivityNotFoundException missing) {
            return false;
        }
    }
}
