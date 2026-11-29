package com.shrawan13.bmf;

import android.app.Activity;
import android.content.SharedPreferences;
import android.os.Bundle;

import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;

import org.libsdl.app.SDLActivity;

import com.google.zxing.client.android.ScanContract;
import com.google.zxing.client.android.ScanOptions;

/**
 * SDL3 is linked statically into libmain.so, so the default SDLActivity's
 * attempt to load a separate libSDL3.so must be overridden.
 *
 * Also hosts the dev-server QR scanner.
 */
public class BmfActivity extends SDLActivity {
    private static final String PREFS = "bmf_dev";
    private static final String KEY_URL = "dev_url";

    private ActivityResultLauncher<ScanOptions> barcodeLauncher;

    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        barcodeLauncher = registerForActivityResult(new ScanContract(), result -> {
            if (result.getContents() != null) {
                setDevUrl(result.getContents().trim());
                onDevUrl(result.getContents().trim());
            }
        });
        super.onCreate(savedInstanceState);
    }

    public static native void onDevUrl(String url);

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
        ScanOptions options = new ScanOptions();
        options.setPrompt("Scan the bmf dev server QR code");
        options.setDesiredBarcodeFormats(ScanOptions.QR_CODE);
        options.setBeepEnabled(false);
        barcodeLauncher.launch(options);
    }
}
