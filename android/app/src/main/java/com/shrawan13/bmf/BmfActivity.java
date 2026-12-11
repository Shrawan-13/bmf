package com.shrawan13.bmf;

import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.Bundle;

import com.google.zxing.integration.android.IntentIntegrator;
import com.google.zxing.integration.android.IntentResult;
import org.libsdl.app.SDLActivity;

/**
 * SDL3 is linked statically into libmain.so, so the default SDLActivity's
 * attempt to load a separate libSDL3.so must be overridden.
 *
 * Also hosts: dev-server QR scanning, the persisted dev URL, the app-private
 * files directory for hot-reloaded code, and shake-to-debug detection.
 */
public class BmfActivity extends SDLActivity {
    private static final String PREFS = "bmf_dev";
    private static final String KEY_URL = "dev_url";
    private static final float SHAKE_THRESHOLD_G = 2.7f;
    private static final long SHAKE_DEBOUNCE_MS = 900;

    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        // Base directory for Lua/Kotlin downloads (net.http_download).
        BmfKotlin.filesDir = getFilesDir().getAbsolutePath();
    }

    public static native void onDevUrl(String url);
    public static native void onShake();

    public float getDisplayDensity() {
        return getResources().getDisplayMetrics().density;
    }

    /** Absolute path of the app-private files dir (hot-reload storage). */
    public String getFilesPath() {
        return getFilesDir().getAbsolutePath();
    }

    public String getDevUrl() {
        SharedPreferences p = getSharedPreferences(PREFS, Activity.MODE_PRIVATE);
        return p.getString(KEY_URL, "");
    }

    public void setDevUrl(String url) {
        getSharedPreferences(PREFS, Activity.MODE_PRIVATE)
                .edit().putString(KEY_URL, url).apply();
    }

    /** Called from Lua via bmf.scan_qr(). */
    public void scanDevUrl() {
        IntentIntegrator integrator = new IntentIntegrator(this);
        integrator.setPrompt("Scan the bmf dev server QR code");
        integrator.setDesiredBarcodeFormats(IntentIntegrator.QR_CODE);
        integrator.setBeepEnabled(false);
        integrator.initiateScan();
    }

    // --- Shake-to-debug -------------------------------------------------
    private long lastShakeMs = 0;
    private SensorManager sensorManager;
    private final SensorEventListener shakeListener = new SensorEventListener() {
        @Override
        public void onSensorChanged(SensorEvent event) {
            float x = event.values[0];
            float y = event.values[1];
            float z = event.values[2];
            float gForce = (float) Math.sqrt(x * x + y * y + z * z)
                    / SensorManager.STANDARD_GRAVITY;
            long now = System.currentTimeMillis();
            if (gForce > SHAKE_THRESHOLD_G && now - lastShakeMs > SHAKE_DEBOUNCE_MS) {
                lastShakeMs = now;
                onShake();
            }
        }

        @Override
        public void onAccuracyChanged(Sensor sensor, int accuracy) {
        }
    };

    private void registerShake() {
        sensorManager = (SensorManager) getSystemService(Context.SENSOR_SERVICE);
        if (sensorManager != null) {
            Sensor accelerometer = sensorManager.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
            if (accelerometer != null) {
                sensorManager.registerListener(shakeListener, accelerometer,
                        SensorManager.SENSOR_DELAY_GAME);
            }
        }
    }

    private void unregisterShake() {
        if (sensorManager != null) {
            sensorManager.unregisterListener(shakeListener);
        }
    }

    private final BroadcastReceiver devUrlReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            String url = intent.getStringExtra("url");
            if (url != null) {
                setDevUrl(url);
                onDevUrl(url);
            }
        }
    };

    /** adb shell am broadcast -a bmf.debug.toggle  (testing shake flow). */
    private final BroadcastReceiver debugReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            lastShakeMs = System.currentTimeMillis();
            onShake();
        }
    };

    @Override
    protected void onResume() {
        super.onResume();
        registerReceiver(devUrlReceiver, new IntentFilter("bmf.dev.url"),
                Context.RECEIVER_EXPORTED);
        registerReceiver(debugReceiver, new IntentFilter("bmf.debug.toggle"),
                Context.RECEIVER_EXPORTED);
        registerShake();
    }

    @Override
    protected void onPause() {
        unregisterReceiver(devUrlReceiver);
        unregisterReceiver(debugReceiver);
        unregisterShake();
        try {
            sensorManager.unregisterListener(shakeListener);
        } catch (Exception ignored) {
        }
        super.onPause();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        IntentResult result = IntentIntegrator.parseActivityResult(requestCode, resultCode, data);
        if (result != null && result.getContents() != null) {
            String url = result.getContents().trim();
            setDevUrl(url);
            onDevUrl(url);
        } else {
            super.onActivityResult(requestCode, resultCode, data);
        }
    }
}
