package com.xer.nativesdk;

import android.util.Base64;

import org.json.JSONObject;

/** Java facade over the scoped XER cache storage API. */
public final class XerCache {
    private XerCache() {
    }

    public static String root() throws XerNativeException {
        return String.valueOf(XerNative.invokeResult("cache", "root", XerNative.payload()));
    }

    public static String path(String scope, String key, String name, boolean temporary)
            throws XerNativeException {
        return String.valueOf(XerNative.invokeResult("cache", "path", payload(scope, key, name, temporary)));
    }

    public static boolean exists(String scope, String key, String name, boolean temporary)
            throws XerNativeException {
        final Object value = XerNative.invokeResult("cache", "exists", payload(scope, key, name, temporary));
        return value instanceof Boolean ? (Boolean) value : Boolean.parseBoolean(String.valueOf(value));
    }

    public static void writeText(String scope, String key, String name, String text, boolean temporary)
            throws XerNativeException {
        final JSONObject payload = payload(scope, key, name, temporary);
        XerNative.put(payload, "text", text);
        XerNative.invokeObject("cache", "writeText", payload);
    }

    public static String readText(String scope, String key, String name, boolean temporary)
            throws XerNativeException {
        return String.valueOf(XerNative.invokeResult("cache", "readText", payload(scope, key, name, temporary)));
    }

    public static void writeBytes(String scope, String key, String name, byte[] data, boolean temporary)
            throws XerNativeException {
        final JSONObject payload = payload(scope, key, name, temporary);
        XerNative.put(payload, "data", Base64.encodeToString(data, Base64.NO_WRAP));
        XerNative.invokeObject("cache", "writeBase64", payload);
    }

    public static byte[] readBytes(String scope, String key, String name, boolean temporary)
            throws XerNativeException {
        final String encoded = String.valueOf(XerNative.invokeResult("cache", "readBase64", payload(scope, key, name, temporary)));
        return Base64.decode(encoded, Base64.NO_WRAP);
    }

    public static void remove(String scope, String key, String name, boolean temporary)
            throws XerNativeException {
        XerNative.invokeObject("cache", "remove", payload(scope, key, name, temporary));
    }

    private static JSONObject payload(String scope, String key, String name, boolean temporary) {
        final JSONObject payload = XerNative.payload("scope", scope);
        XerNative.put(payload, "key", key);
        XerNative.put(payload, "name", name);
        XerNative.put(payload, "temporary", temporary);
        return payload;
    }
}
