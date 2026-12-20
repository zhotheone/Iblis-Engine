package com.iblisengine.app;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.widget.Toast;

import java.io.File;

/**
 * Ensures /sdcard/IblisEngine is accessible on Android 11+ (Scoped Storage) before launching SDLActivity.
 * Once granted, this activity forwards immediately to IblisActivity.
 */
public class SetupActivity extends Activity {
    private boolean mAskedPermission = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        checkStorageAndLaunch();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (mAskedPermission) {
            mAskedPermission = false;
            checkStorageAndLaunch();
        }
    }

    private void checkStorageAndLaunch() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && !Environment.isExternalStorageManager()) {
            mAskedPermission = true;
            Toast.makeText(this, "Grant file access so Iblis Engine can read /sdcard/IblisEngine", Toast.LENGTH_LONG).show();
            try {
                Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
                intent.setData(Uri.parse("package:" + getPackageName()));
                startActivity(intent);
            } catch (Exception e) {
                Intent intent = new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION);
                startActivity(intent);
            }
            return;
        }

        // Create /sdcard/IblisEngine automatically so the user can drop MPQ files straight into it
        File dir = new File(Environment.getExternalStorageDirectory(), "IblisEngine");
        if (!dir.exists()) {
            dir.mkdirs();
        }

        startActivity(new Intent(this, IblisActivity.class));
        finish();
    }
}
