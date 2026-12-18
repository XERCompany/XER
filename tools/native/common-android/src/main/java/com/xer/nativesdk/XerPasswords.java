package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade over XER::Content::PasswordGen. */
public final class XerPasswords {
    private XerPasswords() {
    }

    public static String generate(int length, boolean lower, boolean upper, boolean digits, boolean symbols)
            throws XerNativeException {
        final JSONObject payload = XerNative.payload("length", length);
        XerNative.put(payload, "lower", lower);
        XerNative.put(payload, "upper", upper);
        XerNative.put(payload, "digits", digits);
        XerNative.put(payload, "symbols", symbols);
        return String.valueOf(XerNative.invokeResult("passwords", "generate", payload));
    }

    public static String generate() throws XerNativeException {
        return generate(20, true, true, true, true);
    }

    public static boolean isStrongEnough(String password, int minLength) throws XerNativeException {
        final JSONObject payload = XerNative.payload("password", password);
        XerNative.put(payload, "minLength", minLength);
        return Boolean.TRUE.equals(XerNative.invokeResult("passwords", "strength", payload));
    }

    public static JSONArray presets() throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("passwords", "presets", XerNative.payload());
    }
}
