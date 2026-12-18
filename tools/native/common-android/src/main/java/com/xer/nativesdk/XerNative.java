package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Core Java entry point for the extended XER JNI API. */
public final class XerNative {
    static {
        System.loadLibrary("xer_native_app");
    }

    private XerNative() {
    }

    public static native String catalog();
    public static native String invoke(String module, String operation, String payloadJson);

    public static JSONObject catalogObject() throws XerNativeException {
        try {
            return new JSONObject(catalog());
        } catch (JSONException error) {
            throw new XerNativeException("invalid XER catalog JSON: " + error.getMessage());
        }
    }

    public static JSONObject invokeObject(String module, String operation, JSONObject payload)
            throws XerNativeException {
        final String payloadText = payload == null ? "{}" : payload.toString();
        try {
            final JSONObject response = new JSONObject(invoke(module, operation, payloadText));
            if (!response.optBoolean("ok", false)) {
                throw new XerNativeException(response.optString("error", "XER native call failed"));
            }
            return response;
        } catch (JSONException error) {
            throw new XerNativeException("invalid XER response JSON: " + error.getMessage());
        }
    }

    public static Object invokeResult(String module, String operation, JSONObject payload)
            throws XerNativeException {
        return invokeObject(module, operation, payload).opt("result");
    }

    public static JSONObject payload() {
        return new JSONObject();
    }

    public static JSONObject payload(String key, Object value) {
        final JSONObject out = payload();
        try {
            out.put(key, value);
        } catch (JSONException ignored) {
            throw new IllegalArgumentException("cannot encode payload field " + key);
        }
        return out;
    }


    public static void put(JSONObject object, String key, Object value) {
        try {
            object.put(key, value);
        } catch (JSONException error) {
            throw new IllegalArgumentException("cannot encode payload field " + key, error);
        }
    }

    public static byte[] bytes(JSONArray array) {
        if (array == null) return new byte[0];
        final byte[] out = new byte[array.length()];
        for (int i = 0; i < array.length(); ++i) {
            out[i] = (byte) array.optInt(i, 0);
        }
        return out;
    }

    public static JSONArray bytes(byte[] data) {
        final JSONArray out = new JSONArray();
        if (data != null) {
            for (byte value : data) out.put(value & 0xff);
        }
        return out;
    }
}
