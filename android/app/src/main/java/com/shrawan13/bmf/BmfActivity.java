package com.shrawan13.bmf;

import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.os.Bundle;

import com.google.zxing.integration.android.IntentIntegrator;
import com.google.zxing.integration.android.IntentResult;
import org.libsdl.app.SDLActivity;

/**
 * SDL3 is linked statically into libmain.so, so the default SDLActivity's
 * attempt to load a separate libSDL3.so must be overridden.
 *
 * Also hosts the dev-server QR scanner.
 */
public class BmfActivity extends SDLActivity {
    private static final String PREFS = "bmf_dev";
    private static final String KEY_URL = "dev_url";

    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }

    public static native void onDevUrl(String url);

    public float getDisplayDensity() {
        return getResources().getDisplayMetrics().density;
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

    @Override
    protected void onResume() {
        super.onResume();
        registerReceiver(devUrlReceiver, new IntentFilter("bmf.dev.url"),
                Context.RECEIVER_EXPORTED);
    }

    @Override
    protected void onPause() {
        unregisterReceiver(devUrlReceiver);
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
