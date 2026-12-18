package com.xer.nativesdk;

import android.util.Base64;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade over the XER TZ indexed container API. */
public final class XerTz {
    private XerTz() {
    }

    public static void packDirectory(String dir, String outputPath) throws XerNativeException {
        final JSONObject payload = XerNative.payload("dir", dir);
        XerNative.put(payload, "outputPath", outputPath);
        XerNative.invokeObject("tz", "packDir", payload);
    }

    public static void write(String outputPath, JSONObject filesBase64ByName) throws XerNativeException {
        final JSONObject payload = XerNative.payload("outputPath", outputPath);
        XerNative.put(payload, "files", filesBase64ByName);
        XerNative.invokeObject("tz", "write", payload);
    }

    public static JSONObject verify(String path) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("tz", "verify", XerNative.payload("path", path));
    }

    public static JSONArray list(String path) throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("tz", "list", XerNative.payload("path", path));
    }

    public static byte[] readEntry(String path, String entry) throws XerNativeException {
        final JSONObject payload = XerNative.payload("path", path);
        XerNative.put(payload, "entry", entry);
        final String encoded = String.valueOf(XerNative.invokeResult("tz", "readEntry", payload));
        return Base64.decode(encoded, Base64.NO_WRAP);
    }
}
