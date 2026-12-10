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
                default:
                    return err("unknown Kotlin method: " + name);
            }
        } catch (JSONException e) {
            return err("invalid JSON args: " + e.getMessage());
        } catch (Exception e) {
            return err(String.valueOf(e.getMessage()));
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
