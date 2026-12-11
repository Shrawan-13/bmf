package com.shrawan13.bmf;

import android.os.Build;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.atomic.AtomicLong;
import java.util.zip.GZIPInputStream;

/**
 * Native (Java/Kotlin) side of the Lua bridge.
 *
 * Lua calls:  bmf.kotlin("example.greet", "{\"name\":\"Ada\"}")
 * This class receives: dispatch("example.greet", "{\"name\":\"Ada\"}")
 * and returns a JSON string.
 *
 * HTTP API (all via the platform network stack: TLS, redirects):
 *   net.http        {method?, url, headers?, body?, body_base64?,
 *                    timeout_ms?, connect_ms?, read_ms?,
 *                    follow_redirects?, max_bytes?, max_retries?}
 *                   -> {"status":N,"headers":{...},"body":"..."}
 *   net.http_get    {url, ...same options as net.http minus method/body}
 *                   -> same as net.http with GET
 *   net.http_async  same args as net.http -> {"id":N}
 *   net.http_poll   {"id":N} -> {"done":false} or the net.http result
 *   net.http_cancel {"id":N} -> {"cancelled":bool}
 *   net.http_download {url, path, headers?, ...} -> writes the raw bytes to
 *                   <filesDir>/<path> and returns
 *                   {"status":N,"path":"<abs>","bytes":N,"content_type":"..."}
 *
 * Projects with their own Kotlin modules expose the same static signature:
 *     object BmfKotlin {
 *         @JvmStatic fun dispatch(name: String, args: String): String { ... }
 *     }
 * Kotlin/Java changes require an APK rebuild. Lua/RML/RCSS changes hot-reload.
 */
public final class BmfKotlin {

    /** Set by BmfActivity.onCreate; base dir for net.http_download. */
    public static volatile String filesDir = "";

    private BmfKotlin() {}

    // --- async HTTP registry -------------------------------------------
    private static final ExecutorService EXECUTOR =
            Executors.newCachedThreadPool(r -> {
                Thread t = new Thread(r, "bmf-http");
                t.setDaemon(true);
                return t;
            });
    private static final AtomicLong NEXT_ID = new AtomicLong(1);
    private static final ConcurrentHashMap<Long, AsyncResult> ASYNC = new ConcurrentHashMap<>();

    private static final class AsyncResult {
        volatile boolean done = false;
        volatile String json; // full net.http result JSON once done
        Future<?> future;
    }

    // --- simple per-host cookie jar (name=value pairs joined by "; ") --
    private static final ConcurrentHashMap<String, String> COOKIES = new ConcurrentHashMap<>();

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
                    args.put("method", "GET");
                    return executeHttp(args);
                }
                case "net.http": {
                    return executeHttp(args);
                }
                case "net.http_async": {
                    long id = NEXT_ID.getAndIncrement();
                    AsyncResult slot = new AsyncResult();
                    ASYNC.put(id, slot);
                    slot.future = EXECUTOR.submit(() -> {
                        try {
                            slot.json = executeHttp(args);
                        } catch (Exception e) {
                            slot.json = err("net.http failed: " + e.getMessage());
                        }
                        slot.done = true;
                    });
                    return "{\"id\":" + id + "}";
                }
                case "net.http_poll": {
                    long id = args.optLong("id", -1);
                    AsyncResult slot = ASYNC.get(id);
                    if (slot == null) {
                        return "{\"done\":true,\"error\":\"unknown async id\"}";
                    }
                    if (!slot.done) {
                        return "{\"done\":false}";
                    }
                    ASYNC.remove(id);
                    JSONObject out = new JSONObject(slot.json == null ? "{}" : slot.json);
                    out.put("done", true);
                    return out.toString();
                }
                case "net.http_cancel": {
                    long id = args.optLong("id", -1);
                    AsyncResult slot = ASYNC.remove(id);
                    boolean cancelled = slot != null && slot.future != null
                            && slot.future.cancel(true);
                    return "{\"cancelled\":" + cancelled + "}";
                }
                case "net.http_download": {
                    return executeDownload(args);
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

    // --- HTTP core ------------------------------------------------------

    private static String executeHttp(JSONObject args) {
        String url = args.optString("url", "");
        if (url.isEmpty()) {
            return err("http: empty url");
        }
        int maxRetries = Math.min(3, Math.max(0, args.optInt("max_retries", 0)));
        Exception lastError = null;
        for (int attempt = 0; attempt <= maxRetries; attempt++) {
            try {
                return doHttp(args, url);
            } catch (Exception e) {
                lastError = e;
                if (attempt < maxRetries) {
                    try {
                        Thread.sleep(300L * (1L << attempt));
                    } catch (InterruptedException ie) {
                        Thread.currentThread().interrupt();
                        break;
                    }
                }
            }
        }
        return err("http failed: " + (lastError == null ? "?" : lastError.getMessage()));
    }

    private static final class HttpResult {
        int status;
        Map<String, java.util.List<String>> headers;
        byte[] bodyBytes;
        String contentType;
    }

    private static HttpResult doHttpRaw(JSONObject args, String urlStr, File destFile) throws Exception {
        String method = args.optString("method", "GET").toUpperCase();
        URL url = new URL(urlStr);
        HttpURLConnection conn = (HttpURLConnection) url.openConnection();
        conn.setRequestMethod(method);
        int timeoutMs = args.optInt("timeout_ms", 15000);
        conn.setConnectTimeout(args.optInt("connect_ms", timeoutMs));
        conn.setReadTimeout(args.optInt("read_ms", timeoutMs));
        conn.setInstanceFollowRedirects(args.optBoolean("follow_redirects", true));
        conn.setRequestProperty("User-Agent", "bmf/0.1 (Lua app framework)");
        boolean callerSetCookie = false;

        JSONObject headers = args.optJSONObject("headers");
        if (headers != null) {
            java.util.Iterator<String> it = headers.keys();
            while (it.hasNext()) {
                String key = it.next();
                String value = headers.optString(key, "");
                conn.setRequestProperty(key, value);
                if (key.equalsIgnoreCase("Cookie")) callerSetCookie = true;
            }
        }
        if (!callerSetCookie) {
            String cookie = COOKIES.get(url.getHost());
            if (cookie != null && !cookie.isEmpty()) {
                conn.setRequestProperty("Cookie", cookie);
            }
        }

        byte[] payload = null;
        if (args.has("body_base64")) {
            payload = Base64.getDecoder().decode(args.optString("body_base64", ""));
        } else if (args.has("body")) {
            payload = args.optString("body", "").getBytes(StandardCharsets.UTF_8);
        }
        if (payload != null && !method.equals("GET") && !method.equals("HEAD")) {
            conn.setDoOutput(true);
            try (OutputStream os = conn.getOutputStream()) {
                os.write(payload);
            }
        }

        HttpResult result = new HttpResult();
        result.status = conn.getResponseCode();
        result.headers = conn.getHeaderFields();
        result.contentType = conn.getContentType();

        // Cookie jar: remember name=value pairs from Set-Cookie.
        if (result.headers != null) {
            for (Map.Entry<String, java.util.List<String>> e : result.headers.entrySet()) {
                if (e.getKey() != null && e.getKey().equalsIgnoreCase("Set-Cookie")) {
                    for (String setCookie : e.getValue()) {
                        String pair = setCookie.split(";", 2)[0].trim();
                        if (!pair.isEmpty()) {
                            String prev = COOKIES.get(url.getHost());
                            COOKIES.put(url.getHost(), prev == null || prev.isEmpty()
                                    ? pair : prev + "; " + pair);
                        }
                    }
                }
            }
        }

        InputStream in = result.status >= 400 ? conn.getErrorStream() : conn.getInputStream();
        long maxBytes = Math.max(1024, Math.min(20_000_000L, args.optLong("max_bytes", 2_000_000L)));
        if (destFile != null) {
            long cap = Math.max(maxBytes, args.optLong("max_download_bytes", 50_000_000L));
            copyToFile(in, destFile, cap);
            result.bodyBytes = new byte[0];
        } else if (in != null) {
            boolean gzipped = false;
            if (result.headers != null) {
                for (Map.Entry<String, java.util.List<String>> e : result.headers.entrySet()) {
                    if (e.getKey() != null && e.getKey().equalsIgnoreCase("Content-Encoding")
                            && e.getValue().toString().toLowerCase().contains("gzip")) {
                        gzipped = true;
                    }
                }
            }
            InputStream bodyIn = gzipped ? new GZIPInputStream(in) : in;
            result.bodyBytes = readAll(bodyIn, maxBytes);
        } else {
            result.bodyBytes = new byte[0];
        }
        conn.disconnect();
        return result;
    }

    private static String doHttp(JSONObject args, String url) throws Exception {
        HttpResult r = doHttpRaw(args, url, null);
        JSONObject out = new JSONObject();
        out.put("status", r.status);
        JSONObject hdrs = new JSONObject();
        if (r.headers != null) {
            for (Map.Entry<String, java.util.List<String>> e : r.headers.entrySet()) {
                if (e.getKey() == null) continue;
                hdrs.put(e.getKey().toLowerCase(), String.join(", ", e.getValue()));
            }
        }
        out.put("headers", hdrs);
        out.put("body", new String(r.bodyBytes, StandardCharsets.UTF_8));
        if (r.contentType != null) out.put("content_type", r.contentType);
        return out.toString();
    }

    private static String executeDownload(JSONObject args) {
        String url = args.optString("url", "");
        String path = args.optString("path", "");
        if (url.isEmpty() || path.isEmpty()) {
            return err("http_download: url and path required");
        }
        if (filesDir.isEmpty()) {
            return err("http_download: filesDir not set");
        }
        try {
            File base = new File(filesDir).getCanonicalFile();
            File dest = new File(base, path).getCanonicalFile();
            if (!dest.getPath().startsWith(base.getPath() + File.separator)) {
                return err("http_download: path escapes app storage");
            }
            if (dest.getParentFile() != null) {
                //noinspection ResultOfMethodCallIgnored
                dest.getParentFile().mkdirs();
            }
            args.put("method", args.optString("method", "GET"));
            HttpResult r = doHttpRaw(args, url, dest);
            JSONObject out = new JSONObject();
            out.put("status", r.status);
            out.put("path", dest.getAbsolutePath());
            out.put("bytes", dest.length());
            if (r.contentType != null) out.put("content_type", r.contentType);
            return out.toString();
        } catch (Exception e) {
            return err("http_download failed: " + e.getMessage());
        }
    }

    private static byte[] readAll(InputStream in, long maxBytes) throws Exception {
        ByteArrayOutputStream buf = new ByteArrayOutputStream();
        byte[] chunk = new byte[8192];
        long total = 0;
        int n;
        while ((n = in.read(chunk)) != -1) {
            total += n;
            if (total > maxBytes) {
                throw new Exception("body exceeds max_bytes=" + maxBytes);
            }
            buf.write(chunk, 0, n);
        }
        return buf.toByteArray();
    }

    private static void copyToFile(InputStream in, File dest, long cap) throws Exception {
        if (in == null) {
            //noinspection ResultOfMethodCallIgnored
            dest.createNewFile();
            return;
        }
        try (OutputStream os = new FileOutputStream(dest)) {
            byte[] chunk = new byte[8192];
            long total = 0;
            int n;
            while ((n = in.read(chunk)) != -1) {
                total += n;
                if (total > cap) {
                    throw new Exception("download exceeds cap=" + cap);
                }
                os.write(chunk, 0, n);
            }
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
