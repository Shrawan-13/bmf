package com.shrawan13.bmf;

import android.os.Build;

import org.json.JSONException;
import org.json.JSONObject;

/**
 * Native (Java/Kotlin) side of the Lua bridge.
 *
 * Lua calls:  bmf.kotlin("example.greet", "{\"name\":\"Ada\"}")
 * This class receives: dispatch("example.greet", "{\"name\":\"Ada\"}")
 * and returns a JSON string: {"result":"Hello from Kotlin, Ada!"}
 *
 * Projects written in Kotlin expose the same static signature:
 *
 *     object BmfKotlin {
 *         @JvmStatic fun dispatch(name: String, args: String): String { ... }
 *     }
 *
 * Kotlin/Java changes require an APK rebuild. Lua/RML/RCSS changes hot-reload.
 */
public final class BmfKotlin {

    private BmfKotlin() {}

    public static String dispatch(String name, String argsJson) {
        try {
            JSONObject args = (argsJson == null || argsJson.isEmpty())
                    ? new JSONObject()
                    : new JSONObject(argsJson);
            switch (name) {
                case "example.greet": {
                    String who = args.optString("name", "world");
                    return ok("Hello from Kotlin, " + who + "!");
                }
                case "example.add": {
                    int a = args.optInt("a", 0);
                    int b = args.optInt("b", 0);
                    return "{\"result\":" + (a + b) + "}";
                }
                case "example.device": {
                    JSONObject out = new JSONObject();
                    out.put("model", Build.MODEL);
                    out.put("manufacturer", Build.MANUFACTURER);
                    out.put("sdk", Build.VERSION.SDK_INT);
                    return "{\"result\":" + out.toString() + "}";
                }
                case "net.http_get": {
                    // Generic HTTP(S) GET via the platform stack (TLS,
                    // redirects): {"url": "..."} -> {"status":N,"body":"..."}
                    // or {"error":"..."}. Synchronous: callers on the UI
                    // thread should keep requests infrequent/short.
                    String url = args.optString("url", "");
                    if (url.isEmpty()) {
                        return err("net.http_get: empty url");
                    }
                    return httpGet(url);
                }
                default:
                    return err("unknown Kotlin method: " + name);
            }
        } catch (JSONException e) {
            return err("invalid JSON args: " + e.getMessage());
        } catch (Exception e) {
            return err(String.valueOf(e.getMessage()));
        }
    }

    private static String httpGet(String url) {
        java.net.HttpURLConnection conn = null;
        try {
            conn = (java.net.HttpURLConnection) new java.net.URL(url).openConnection();
            conn.setRequestMethod("GET");
            conn.setConnectTimeout(10000);
            conn.setReadTimeout(15000);
            conn.setInstanceFollowRedirects(true);
            conn.setRequestProperty("User-Agent", "bmf-music/0.1 (Lua app; archive.org search client)");
            conn.setRequestProperty("Accept", "application/json, text/plain, */*");
            int status = conn.getResponseCode();
            java.io.InputStream in = status >= 400 ? conn.getErrorStream() : conn.getInputStream();
            String body = "";
            if (in != null) {
                java.io.ByteArrayOutputStream buf = new java.io.ByteArrayOutputStream();
                byte[] chunk = new byte[8192];
                int total = 0;
                int n;
                while ((n = in.read(chunk)) != -1) {
                    total += n;
                    if (total > 2_000_000) {
                        return err("net.http_get: body too large");
                    }
                    buf.write(chunk, 0, n);
                }
                body = buf.toString("UTF-8");
            }
            JSONObject out = new JSONObject();
            out.put("status", status);
            out.put("body", body);
            return out.toString();
        } catch (Exception e) {
            return err("net.http_get failed: " + e.getMessage());
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    private static String ok(String result) {
        try {
            return new JSONObject().put("result", result).toString();
        } catch (JSONException e) {
            return "{\"result\":\"\"}";
        }
    }

    private static String err(String message) {
        try {
            return new JSONObject().put("error", message).toString();
        } catch (JSONException e) {
            return "{\"error\":\"bridge error\"}";
        }
    }
}
