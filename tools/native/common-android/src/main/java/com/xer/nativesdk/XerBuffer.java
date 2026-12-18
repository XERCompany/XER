package com.xer.nativesdk;

import android.util.Base64;

import org.json.JSONArray;
import org.json.JSONObject;

/** Binary buffer helpers backed by the range-v3 XER Buffer implementation. */
public final class XerBuffer {
    private XerBuffer() {
    }

    public static byte[] concat(byte[] first, byte[]... segments) throws XerNativeException {
        final JSONObject payload = payload(first);
        final JSONArray array = new JSONArray();
        if (segments != null) {
            for (byte[] segment : segments) array.put(Base64.encodeToString(segment, Base64.NO_WRAP));
        }
        XerNative.put(payload, "segmentsBase64", array);
        return decode((String) XerNative.invokeResult("buffer", "concat", payload));
    }

    public static byte[] slice(byte[] data, long start) throws XerNativeException {
        final JSONObject payload = payload(data);
        XerNative.put(payload, "start", start);
        return decode((String) XerNative.invokeResult("buffer", "slice", payload));
    }

    public static byte[] slice(byte[] data, long start, long end) throws XerNativeException {
        final JSONObject payload = payload(data);
        XerNative.put(payload, "start", start);
        XerNative.put(payload, "end", end);
        return decode((String) XerNative.invokeResult("buffer", "slice", payload));
    }

    public static long indexOf(byte[] data, byte[] needle, long offset) throws XerNativeException {
        return numberOp("indexOf", data, needle, offset);
    }

    public static long lastIndexOf(byte[] data, byte[] needle) throws XerNativeException {
        final JSONObject payload = payload(data);
        XerNative.put(payload, "needleBase64", Base64.encodeToString(needle, Base64.NO_WRAP));
        final Object value = XerNative.invokeResult("buffer", "lastIndexOf", payload);
        return value instanceof Number ? ((Number) value).longValue() : Long.parseLong(String.valueOf(value));
    }

    public static boolean equals(byte[] left, byte[] right) throws XerNativeException {
        final JSONObject payload = payload(left);
        XerNative.put(payload, "needleBase64", Base64.encodeToString(right, Base64.NO_WRAP));
        final Object value = XerNative.invokeResult("buffer", "equals", payload);
        return value instanceof Boolean ? (Boolean) value : Boolean.parseBoolean(String.valueOf(value));
    }

    public static byte[] swap16(byte[] data) throws XerNativeException { return swap("swap16", data); }
    public static byte[] swap32(byte[] data) throws XerNativeException { return swap("swap32", data); }
    public static byte[] swap64(byte[] data) throws XerNativeException { return swap("swap64", data); }

    public static String utf8(byte[] data, boolean normalize) throws XerNativeException {
        final JSONObject payload = payload(data);
        XerNative.put(payload, "normalize", normalize);
        return String.valueOf(XerNative.invokeResult("buffer", "utf8", payload));
    }

    private static byte[] swap(String operation, byte[] data) throws XerNativeException {
        return decode((String) XerNative.invokeResult("buffer", operation, payload(data)));
    }

    private static long numberOp(String operation, byte[] data, byte[] needle, long offset)
            throws XerNativeException {
        final JSONObject payload = payload(data);
        XerNative.put(payload, "needleBase64", Base64.encodeToString(needle, Base64.NO_WRAP));
        XerNative.put(payload, "offset", offset);
        final Object value = XerNative.invokeResult("buffer", operation, payload);
        return value instanceof Number ? ((Number) value).longValue() : Long.parseLong(String.valueOf(value));
    }

    private static JSONObject payload(byte[] data) {
        return XerNative.payload("dataBase64", Base64.encodeToString(data, Base64.NO_WRAP));
    }

    private static byte[] decode(String encoded) {
        return Base64.decode(encoded, Base64.NO_WRAP);
    }
}
