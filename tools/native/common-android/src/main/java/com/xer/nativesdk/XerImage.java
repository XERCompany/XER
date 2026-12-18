package com.xer.nativesdk;

import org.json.JSONObject;

/** Java facade over XER image decoding, transforms, and encoding. */
public final class XerImage {
    private XerImage() {
    }

    private static JSONObject io(String inputPath, String outputPath) {
        final JSONObject payload = XerNative.payload("inputPath", inputPath);
        XerNative.put(payload, "outputPath", outputPath);
        return payload;
    }

    public static JSONObject probe(String path) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("image", "probe", XerNative.payload("inputPath", path));
    }

    public static JSONObject convert(String inputPath, String outputPath, int quality)
            throws XerNativeException {
        final JSONObject payload = io(inputPath, outputPath);
        XerNative.put(payload, "quality", quality);
        return (JSONObject) XerNative.invokeResult("image", "convert", payload);
    }

    public static JSONObject resize(String inputPath, String outputPath, int width, int height,
                                    boolean nearest, int quality) throws XerNativeException {
        final JSONObject payload = io(inputPath, outputPath);
        XerNative.put(payload, "width", width);
        XerNative.put(payload, "height", height);
        XerNative.put(payload, "quality", quality);
        return (JSONObject) XerNative.invokeResult("image", nearest ? "resizeNearest" : "resize", payload);
    }

    public static JSONObject fit(String inputPath, String outputPath, int maxWidth, int maxHeight,
                                 int quality) throws XerNativeException {
        final JSONObject payload = io(inputPath, outputPath);
        XerNative.put(payload, "maxWidth", maxWidth);
        XerNative.put(payload, "maxHeight", maxHeight);
        XerNative.put(payload, "quality", quality);
        return (JSONObject) XerNative.invokeResult("image", "fit", payload);
    }

    public static JSONObject crop(String inputPath, String outputPath, int x, int y,
                                  int width, int height, int quality) throws XerNativeException {
        final JSONObject payload = io(inputPath, outputPath);
        XerNative.put(payload, "x", x);
        XerNative.put(payload, "y", y);
        XerNative.put(payload, "width", width);
        XerNative.put(payload, "height", height);
        XerNative.put(payload, "quality", quality);
        return (JSONObject) XerNative.invokeResult("image", "crop", payload);
    }

    public static JSONObject rotate90(String inputPath, String outputPath) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("image", "rotate90", io(inputPath, outputPath));
    }

    public static JSONObject rotate180(String inputPath, String outputPath) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("image", "rotate180", io(inputPath, outputPath));
    }

    public static JSONObject rotate270(String inputPath, String outputPath) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("image", "rotate270", io(inputPath, outputPath));
    }

    public static JSONObject flipHorizontal(String inputPath, String outputPath) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("image", "flipHorizontal", io(inputPath, outputPath));
    }

    public static JSONObject flipVertical(String inputPath, String outputPath) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("image", "flipVertical", io(inputPath, outputPath));
    }

    public static JSONObject straighten(String inputPath, String outputPath, float degrees)
            throws XerNativeException {
        final JSONObject payload = io(inputPath, outputPath);
        XerNative.put(payload, "degrees", degrees);
        return (JSONObject) XerNative.invokeResult("image", "straighten", payload);
    }
}
