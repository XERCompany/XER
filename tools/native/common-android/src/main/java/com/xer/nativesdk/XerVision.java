package com.xer.nativesdk;

import org.json.JSONException;
import org.json.JSONObject;

/** Java facade for XER MegaVisionEye QR creation and recognition. */
public final class XerVision {
    static {
        System.loadLibrary("xer_native_app");
    }

    private XerVision() {
    }

    private static native String nativeScanGray(byte[] pixels, int width, int height);

    public static JSONObject capabilities() throws XerNativeException {
        return resultObject(XerNative.invokeResult("mve", "capabilities", XerNative.payload()));
    }

    public static JSONObject encodeQr(String text, String outputPath, String ecLevel, int scale)
            throws XerNativeException {
        return encodeQr(text, outputPath, ecLevel, 0, scale, 4, "#000000", "#FFFFFF", false);
    }

    public static JSONObject encodeQr(String text, String outputPath, String ecLevel, int version,
                                      int scale, int quiet, String foreground, String background,
                                      boolean invert) throws XerNativeException {
        final JSONObject payload = XerNative.payload("text", text);
        XerNative.put(payload, "outputPath", outputPath);
        XerNative.put(payload, "ecLevel", ecLevel);
        XerNative.put(payload, "version", version);
        XerNative.put(payload, "scale", scale);
        XerNative.put(payload, "quiet", quiet);
        XerNative.put(payload, "foreground", foreground);
        XerNative.put(payload, "background", background);
        XerNative.put(payload, "invert", invert);
        return resultObject(XerNative.invokeResult("mve", "qrEncode", payload));
    }

    public static JSONObject decodeQr(String path) throws XerNativeException {
        return resultObject(XerNative.invokeResult("mve", "qrDecode", XerNative.payload("path", path)));
    }

    private static JSONObject resultObject(Object value) throws XerNativeException {
        if (value instanceof JSONObject) return (JSONObject) value;
        throw new XerNativeException("XER vision returned a non-object result");
    }

    public static JSONObject scanGray(byte[] pixels, int width, int height) throws XerNativeException {
        try {
            final JSONObject response = new JSONObject(nativeScanGray(pixels, width, height));
            if (!response.optBoolean("ok", false)) {
                throw new XerNativeException(response.optString("error", "XER vision scan failed"));
            }
            final JSONObject result = response.optJSONObject("result");
            return result == null ? new JSONObject() : result;
        } catch (JSONException error) {
            throw new XerNativeException("invalid XER vision response JSON: " + error.getMessage());
        }
    }
}
