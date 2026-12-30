package org.spark3d.vault;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;

import androidx.core.content.FileProvider;

import org.spark3d.app.SparkActivity;

import java.io.File;

/** The window of Spark Vault, and how it hands files to other apps. */
public class VaultActivity extends SparkActivity {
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
