package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java file API backed by the XER JNI filesystem operations. */
public final class XerFiles {
    private XerFiles() {
    }

    private static JSONObject path(String path) {
        return XerNative.payload("path", path);
    }

    public static boolean exists(String path) throws XerNativeException {
        return Boolean.TRUE.equals(XerNative.invokeResult("files", "exists", path(path)));
    }

    public static boolean isFile(String path) throws XerNativeException {
        return Boolean.TRUE.equals(XerNative.invokeResult("files", "isFile", path(path)));
    }

    public static boolean isDirectory(String path) throws XerNativeException {
        return Boolean.TRUE.equals(XerNative.invokeResult("files", "isDirectory", path(path)));
    }

    public static long size(String path) throws XerNativeException {
        return ((Number) XerNative.invokeResult("files", "size", path(path))).longValue();
    }

    public static String readText(String path) throws XerNativeException {
        return String.valueOf(XerNative.invokeResult("files", "readText", path(path)));
    }

    public static void writeText(String path, String text) throws XerNativeException {
        final JSONObject payload = path(path);
        XerNative.put(payload, "text", text);
        XerNative.invokeObject("files", "writeText", payload);
    }

    public static void appendText(String path, String text) throws XerNativeException {
        final JSONObject payload = path(path);
        XerNative.put(payload, "text", text);
        XerNative.invokeObject("files", "appendText", payload);
    }

    public static byte[] readBytes(String path) throws XerNativeException {
        final String base64 = String.valueOf(XerNative.invokeResult("files", "readBase64", path(path)));
        return XerEncoding.base64Decode(base64);
    }

    public static void writeBytes(String path, byte[] data) throws XerNativeException {
        final String base64 = android.util.Base64.encodeToString(data, android.util.Base64.NO_WRAP);
        final JSONObject payload = path(path);
        XerNative.put(payload, "data", base64);
        XerNative.invokeObject("files", "writeBase64", payload);
    }

    public static boolean delete(String path) throws XerNativeException {
        return Boolean.TRUE.equals(XerNative.invokeResult("files", "delete", path(path)));
    }

    public static void mkdirs(String path) throws XerNativeException {
        XerNative.invokeObject("files", "mkdirs", path(path));
    }

    public static JSONArray list(String path) throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("files", "list", path(path));
    }

    public static void copy(String path, String target) throws XerNativeException {
        final JSONObject payload = path(path);
        XerNative.put(payload, "target", target);
        XerNative.invokeObject("files", "copy", payload);
    }

    public static void rename(String path, String target) throws XerNativeException {
        final JSONObject payload = path(path);
        XerNative.put(payload, "target", target);
        XerNative.invokeObject("files", "rename", payload);
    }
}
