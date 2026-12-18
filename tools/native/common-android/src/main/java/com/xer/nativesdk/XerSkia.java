package com.xer.nativesdk;

import android.util.Base64;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade over the native Skia raster/image bridge. */
public final class XerSkia {
    private XerSkia() {
    }

    public static final class Pixels {
        public final int width;
        public final int height;
        /** Little-endian packed XER RGBA pixels, four bytes per pixel. */
        public final byte[] data;

        private Pixels(int width, int height, byte[] data) {
            this.width = width;
            this.height = height;
            this.data = data;
        }

        JSONObject payload() {
            final JSONObject payload = XerNative.payload();
            XerNative.put(payload, "width", width);
            XerNative.put(payload, "height", height);
            XerNative.put(payload, "pixelsBase64", Base64.encodeToString(data, Base64.NO_WRAP));
            return payload;
        }
    }

    private static Object result(String operation, JSONObject payload) throws XerNativeException {
        return XerNative.invokeResult("skia", operation, payload);
    }

    private static Pixels pixelsResult(String operation, JSONObject payload) throws XerNativeException {
        final JSONObject result = (JSONObject) result(operation, payload);
        return new Pixels(result.optInt("width"), result.optInt("height"),
                Base64.decode(result.optString("pixelsBase64"), Base64.NO_WRAP));
    }

    public static String summary() throws XerNativeException {
        return String.valueOf(result("summary", XerNative.payload()));
    }

    public static boolean isAvailable() throws XerNativeException {
        final Object value = result("available", XerNative.payload());
        return value instanceof Boolean ? (Boolean) value : Boolean.parseBoolean(String.valueOf(value));
    }

    public static JSONObject capabilities() throws XerNativeException {
        return (JSONObject) result("capabilities", XerNative.payload());
    }

    public static JSONArray exportedFunctions() throws XerNativeException {
        return capabilities().optJSONArray("functions");
    }

    public static Pixels decodeFile(String path) throws XerNativeException {
        return pixelsResult("decodeFile", XerNative.payload("path", path));
    }

    public static void encodePngFile(Pixels pixels, String outputPath) throws XerNativeException {
        final JSONObject payload = pixels.payload();
        XerNative.put(payload, "outputPath", outputPath);
        XerNative.invokeObject("skia", "encodePngFile", payload);
    }

    public static void encodeJpegFile(Pixels pixels, String outputPath, int quality) throws XerNativeException {
        final JSONObject payload = pixels.payload();
        XerNative.put(payload, "outputPath", outputPath);
        XerNative.put(payload, "quality", quality);
        XerNative.invokeObject("skia", "encodeJpegFile", payload);
    }

    public static Pixels scale(Pixels pixels, int width, int height, boolean bilinear) throws XerNativeException {
        final JSONObject payload = pixels.payload();
        XerNative.put(payload, "newWidth", width);
        XerNative.put(payload, "newHeight", height);
        XerNative.put(payload, "nearest", !bilinear);
        return pixelsResult("scale", payload);
    }

    public static Pixels crop(Pixels pixels, int x, int y, int width, int height) throws XerNativeException {
        final JSONObject payload = pixels.payload();
        XerNative.put(payload, "x", x);
        XerNative.put(payload, "y", y);
        XerNative.put(payload, "cropWidth", width);
        XerNative.put(payload, "cropHeight", height);
        return pixelsResult("crop", payload);
    }

    public static Pixels flipHorizontal(Pixels pixels) throws XerNativeException {
        return pixelsResult("flipHorizontal", pixels.payload());
    }

    public static Pixels flipVertical(Pixels pixels) throws XerNativeException {
        return pixelsResult("flipVertical", pixels.payload());
    }

    public static Pixels rotate(Pixels pixels, double degrees, String backgroundColor) throws XerNativeException {
        final JSONObject payload = pixels.payload();
        XerNative.put(payload, "degrees", degrees);
        XerNative.put(payload, "background", backgroundColor);
        return pixelsResult("rotate", payload);
    }

    public static Pixels composite(Pixels destination, Pixels source, int dx, int dy,
                                   String blendMode, float alpha) throws XerNativeException {
        final JSONObject payload = destination.payload();
        XerNative.put(payload, "source", source.payload());
        XerNative.put(payload, "dx", dx);
        XerNative.put(payload, "dy", dy);
        XerNative.put(payload, "blendMode", blendMode);
        XerNative.put(payload, "alpha", alpha);
        return pixelsResult("composite", payload);
    }

    public static Pixels adjustBrightnessContrast(Pixels pixels, int brightness, int contrast)
            throws XerNativeException {
        final JSONObject payload = pixels.payload();
        XerNative.put(payload, "brightness", brightness);
        XerNative.put(payload, "contrast", contrast);
        return pixelsResult("adjustBrightnessContrast", payload);
    }

    public static Pixels adjustHsl(Pixels pixels, double hue, double saturation, double lightness)
            throws XerNativeException {
        final JSONObject payload = pixels.payload();
        XerNative.put(payload, "hue", hue);
        XerNative.put(payload, "saturation", saturation);
        XerNative.put(payload, "lightness", lightness);
        return pixelsResult("adjustHsl", payload);
    }

    public static Pixels adjustExposure(Pixels pixels, double exposure, double gamma)
            throws XerNativeException {
        final JSONObject payload = pixels.payload();
        XerNative.put(payload, "exposure", exposure);
        XerNative.put(payload, "gamma", gamma);
        return pixelsResult("adjustExposure", payload);
    }
}
