package com.xer.nativesdk;

import java.util.ArrayList;
import java.util.List;
import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade over XER::Helper::String. */
public final class XerText {
    private XerText() {
    }

    private static JSONObject payload(String key, Object value) {
        return XerNative.payload(key, value);
    }

    private static String string(String operation, JSONObject payload) throws XerNativeException {
        return String.valueOf(XerNative.invokeResult("text", operation, payload));
    }

    private static boolean bool(String operation, JSONObject payload) throws XerNativeException {
        return Boolean.TRUE.equals(XerNative.invokeResult("text", operation, payload));
    }

    public static String normalize(String text) throws XerNativeException {
        return string("normalize", payload("text", text));
    }

    public static String trim(String text) throws XerNativeException {
        return string("trim", payload("text", text));
    }

    public static String lower(String text) throws XerNativeException {
        return string("lower", payload("text", text));
    }

    public static String upper(String text) throws XerNativeException {
        return string("upper", payload("text", text));
    }

    public static String canonicalToken(String text) throws XerNativeException {
        return string("canonicalToken", payload("text", text));
    }

    public static boolean isBlank(String text) throws XerNativeException {
        return bool("isBlank", payload("text", text));
    }

    public static boolean equalsIgnoreCase(String text, String other) throws XerNativeException {
        final JSONObject payload = payload("text", text);
        XerNative.put(payload, "other", other);
        return bool("equalsIgnoreCase", payload);
    }

    public static boolean startsWith(String text, String prefix) throws XerNativeException {
        final JSONObject payload = payload("text", text);
        XerNative.put(payload, "prefix", prefix);
        return bool("startsWith", payload);
    }

    public static boolean endsWith(String text, String suffix) throws XerNativeException {
        final JSONObject payload = payload("text", text);
        XerNative.put(payload, "suffix", suffix);
        return bool("endsWith", payload);
    }

    public static String replaceAll(String text, String from, String to) throws XerNativeException {
        final JSONObject payload = payload("text", text);
        XerNative.put(payload, "from", from);
        XerNative.put(payload, "to", to);
        return string("replaceAll", payload);
    }

    public static List<String> split(String text, char delimiter) throws XerNativeException {
        final JSONObject payload = payload("text", text);
        XerNative.put(payload, "delimiter", String.valueOf(delimiter));
        final JSONArray array = (JSONArray) XerNative.invokeResult("text", "split", payload);
        final ArrayList<String> out = new ArrayList<>();
        for (int i = 0; i < array.length(); ++i) out.add(array.optString(i));
        return out;
    }

    public static List<String> splitLines(String text) throws XerNativeException {
        final JSONArray array = (JSONArray) XerNative.invokeResult("text", "splitLines", payload("text", text));
        final ArrayList<String> out = new ArrayList<>();
        for (int i = 0; i < array.length(); ++i) out.add(array.optString(i));
        return out;
    }

    public static String join(List<String> parts, String separator) throws XerNativeException {
        final JSONArray array = new JSONArray();
        for (String part : parts) array.put(part);
        final JSONObject payload = payload("parts", array);
        XerNative.put(payload, "separator", separator);
        return string("join", payload);
    }
}
