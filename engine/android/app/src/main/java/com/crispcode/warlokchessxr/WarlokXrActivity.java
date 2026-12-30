package com.crispcode.warlokchessxr;

import android.app.NativeActivity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;

import java.util.ArrayList;
import java.util.List;

/**
 * Thin XR NativeActivity host for Warlok Chess XR (Galaxy XR & PICO 4 Ultra).
 *  - Loads Khronos openxr_loader + native libwarlok_xr.so
 *  - Requests runtime hand-tracking permissions cleanly on Android XR and PICO
 *  - Exposes BroadcastReceiver for live adb CVar/telemetry commands:
 *      adb shell am broadcast -a com.crispcode.warlokchessxr.CMD --es cmd "csvprofile start"
 */
public class WarlokXrActivity extends NativeActivity {
    private static final String TAG = "WarlokXR";
    private static final String ACTION_CMD = "com.crispcode.warlokchessxr.CMD";
    private static final int REQ_HAND_PERMS = 1001;

    static {
        try {
            System.loadLibrary("openxr_loader");
        } catch (UnsatisfiedLinkError e) {
            Log.w(TAG, "openxr_loader preload skipped: " + e.getMessage());
        }
        System.loadLibrary("warlok_xr");
    }

    private static native void nativeExecCommand(String cmd);
    private static native void nativeSetHandTrackingAllowed(boolean granted);

    private final BroadcastReceiver cmdReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            if (intent == null) return;
            String cmd = intent.getStringExtra("cmd");
            if (cmd != null && !cmd.isEmpty()) {
                Log.i(TAG, "ADB CMD: " + cmd);
                nativeExecCommand(cmd);
            }
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        requestHandTrackingPermissions();

        IntentFilter filter = new IntentFilter(ACTION_CMD);
        if (Build.VERSION.SDK_INT >= 33) {
            registerReceiver(cmdReceiver, filter, Context.RECEIVER_EXPORTED);
        } else {
            registerReceiver(cmdReceiver, filter);
        }
    }

    @Override
    protected void onDestroy() {
        try {
            unregisterReceiver(cmdReceiver);
        } catch (IllegalArgumentException ignored) {}
        super.onDestroy();
    }

    private void requestHandTrackingPermissions() {
        String[] candidates = new String[] {
            "android.permission.HAND_TRACKING",
            "com.picovr.permission.HAND_TRACKING"
        };
        List<String> needed = new ArrayList<>();
        for (String perm : candidates) {
            try {
                getPackageManager().getPermissionInfo(perm, 0);
                if (checkSelfPermission(perm) != PackageManager.PERMISSION_GRANTED) {
                    needed.add(perm);
                }
            } catch (PackageManager.NameNotFoundException ignored) {
                // Permission belongs to the other headset vendor; ignore cleanly.
            }
        }
        if (!needed.isEmpty()) {
            requestPermissions(needed.toArray(new String[0]), REQ_HAND_PERMS);
        } else {
            Log.i(TAG, "WARLOK_XR_PERMISSION already granted");
            nativeSetHandTrackingAllowed(true);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQ_HAND_PERMS) {
            boolean anyGranted = false;
            for (int r : grantResults) {
                if (r == PackageManager.PERMISSION_GRANTED) anyGranted = true;
            }
            Log.i(TAG, "WARLOK_XR_PERMISSION callback granted=" + anyGranted);
            nativeSetHandTrackingAllowed(anyGranted);
        }
    }
}
