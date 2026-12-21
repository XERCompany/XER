package com.xer.nativesdk;

import org.json.JSONException;
import org.json.JSONObject;

/** Java facade for XER MegaVisionEye photo, camera, document and barcode analysis. */
public final class XerVision {
    static {
        System.loadLibrary("xer_native_app");
    }

    private XerVision() {
    }

    /** Complete QR creation settings exposed by XER MVE and mve_qr_art. */
    public static final class QrCreateOptions {
        public String text = "";
        public String outputPath = "";
        public String ecLevel = "M";
        public int version = 0;
        public int scale = 8;
        public int quiet = 4;
        public String foreground = "#000000";
        public String background = "#FFFFFF";
        public boolean invert = false;
        public String style = "square";
        public boolean useGradient = false;
        public String gradient = "#000000";
        public boolean circularFinders = false;
        public String logoPath = "";
        public double logoFraction = 0.22;
        public String backdropPath = "";
        public double backdropLighten = 0.6;
        public int quality = 95;
    }


    private static native String nativeScanGray(byte[] pixels, int width, int height);

    private static native String nativeAnalyzeGray(byte[] pixels, int width, int height,
                                                    int rowStride, int pixelStride);

    public static JSONObject analyzePhoto(String path) throws XerNativeException {
        return resultObject(XerNative.invokeResult("mve", "analyzePhoto", XerNative.payload("path", path)));
    }

    /** Supply an empty outputPath for detection only. Modes are color, gray and binary. */
    public static JSONObject scanDocument(String path, String outputPath, String mode) throws XerNativeException {
        final JSONObject payload = XerNative.payload("path", path);
        XerNative.put(payload, "outputPath", outputPath);
        XerNative.put(payload, "mode", mode);
        return resultObject(XerNative.invokeResult("mve", "scanDocument", payload));
    }

    /** Analyze an 8-bit Y plane with camera-provided byte strides. */
    public static JSONObject analyzeGray(byte[] pixels, int width, int height, int rowStride, int pixelStride)
            throws XerNativeException {
        return parseScan(nativeAnalyzeGray(pixels, width, height, rowStride, pixelStride));
    }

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

    public static JSONObject encodeQr(QrCreateOptions options) throws XerNativeException {
        final JSONObject payload = XerNative.payload("text", options.text);
        XerNative.put(payload, "outputPath", options.outputPath);
        XerNative.put(payload, "ecLevel", options.ecLevel);
        XerNative.put(payload, "version", options.version);
        XerNative.put(payload, "scale", options.scale);
        XerNative.put(payload, "quiet", options.quiet);
        XerNative.put(payload, "foreground", options.foreground);
        XerNative.put(payload, "background", options.background);
        XerNative.put(payload, "invert", options.invert);
        XerNative.put(payload, "style", options.style);
        XerNative.put(payload, "useGradient", options.useGradient);
        XerNative.put(payload, "gradient", options.gradient);
        XerNative.put(payload, "circularFinders", options.circularFinders);
        XerNative.put(payload, "logoPath", options.logoPath);
        XerNative.put(payload, "logoFraction", options.logoFraction);
        XerNative.put(payload, "backdropPath", options.backdropPath);
        XerNative.put(payload, "backdropLighten", options.backdropLighten);
        XerNative.put(payload, "quality", options.quality);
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
        return parseScan(nativeScanGray(pixels, width, height));
    }

    private static JSONObject parseScan(String json) throws XerNativeException {
        try {
            final JSONObject response = new JSONObject(json);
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
