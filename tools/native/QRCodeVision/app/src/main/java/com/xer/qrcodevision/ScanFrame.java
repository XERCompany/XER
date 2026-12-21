package com.xer.qrcodevision;

import org.json.JSONArray;
import org.json.JSONObject;

import java.net.URI;
import java.net.URISyntaxException;
import java.util.ArrayList;
import java.util.List;

/** Common representation of an MVE photo or a cropped, unrotated CameraX Y plane. */
final class ScanFrame {
    static final class Code {
        final String format;
        final String text;
        final float[] points;
        final int version;
        final String correction;
        final boolean inverted;
        final boolean mirrored;

        Code(JSONObject data, String format, float[] points) {
            this.format = format;
            text = data.optString("text");
            this.points = points;
            version = data.optInt("version");
            correction = data.optString("ecLevel");
            inverted = data.optBoolean("inverted");
            mirrored = data.optBoolean("mirrored");
        }

        boolean isWebLink() {
            try {
                URI uri = new URI(text);
                return ("http".equalsIgnoreCase(uri.getScheme()) || "https".equalsIgnoreCase(uri.getScheme()))
                        && uri.getHost() != null && uri.getRawUserInfo() == null;
            } catch (URISyntaxException invalid) {
                return false;
            }
        }
    }

    enum Hint { DARK, BRIGHT, CONTRAST, BLUR, NONE }

    final List<Code> codes = new ArrayList<>();
    final int width, height, rotation;
    final float[] page;
    final int confidence;
    final int stableFrames;
    final boolean shouldCapture;
    final Hint hint;

    ScanFrame(JSONObject result, int rotation) {
        width = result.optInt("width");
        height = result.optInt("height");
        this.rotation = rotation;
        JSONObject quality = result.optJSONObject("quality");
        if (quality == null) hint = Hint.NONE;
        else if (quality.optBoolean("tooDark")) hint = Hint.DARK;
        else if (quality.optBoolean("tooBright")) hint = Hint.BRIGHT;
        else if (quality.optBoolean("lowContrast")) hint = Hint.CONTRAST;
        else if (quality.optBoolean("blurry")) hint = Hint.BLUR;
        else hint = Hint.NONE;

        JSONObject document = result.optJSONObject("document");
        page = document != null && document.optBoolean("valid") ? corners(document) : null;
        confidence = page == null ? 0 : (int) Math.round(document.optDouble("confidence", 0) * 100);
        stableFrames = result.optInt("stableFrames");
        shouldCapture = page != null && result.optBoolean("shouldCapture");

        JSONArray qr = result.optJSONArray("qrCodes");
        for (int i = 0; qr != null && i < qr.length(); i++) {
            JSONObject data = qr.optJSONObject(i);
            if (readable(data)) codes.add(new Code(data, "QR", corners(data)));
        }
        JSONObject bar = result.optJSONObject("barcode");
        if (readable(bar)) {
            float x = (float) bar.optDouble("centerX");
            float y = (float) bar.optDouble("centerY");
            float half = (float) bar.optDouble("halfWidth");
            float dx = bar.optBoolean("vertical") ? 0 : half;
            float dy = bar.optBoolean("vertical") ? half : 0;
            float[] line = new float[]{x - dx, y - dy, x + dx, y + dy};
            codes.add(new Code(bar, bar.optString("symbology"), finite(line) ? line : null));
        }
    }

    private static boolean readable(JSONObject data) {
        return data != null && data.optBoolean("valid") && !data.isNull("text")
                && !data.optString("text").isEmpty();
    }

    private static boolean finite(float[] points) {
        for (float value : points) if (!Float.isFinite(value)) return false;
        return true;
    }

    private static float[] corners(JSONObject data) {
        JSONArray corners = data.optJSONArray("corners");
        if (corners == null || corners.length() != 4) return null;
        float[] points = new float[8];
        for (int i = 0; i < 4; i++) {
            JSONArray point = corners.optJSONArray(i);
            if (point == null) return null;
            points[i * 2] = (float) point.optDouble(0);
            points[i * 2 + 1] = (float) point.optDouble(1);
        }
        return finite(points) ? points : null;
    }

    // Preserve the selected payload if MVE changes detection order between camera frames.
    int selectionAfter(ScanFrame previous, int index) {
        if (previous == null || index < 0 || index >= previous.codes.size()) return 0;
        Code selected = previous.codes.get(index);
        int match = 0;
        for (int i = 0; i < codes.size(); i++) {
            Code code = codes.get(i);
            if (code.format.equals(selected.format) && code.text.equals(selected.text)) {
                if (i == index) return i;
                match = i;
            }
        }
        return match;
    }

    /** The preview and analysis share a CameraX viewport. Photos use ImageView FIT_CENTER. */
    float[] project(float[] points, int viewWidth, int viewHeight, boolean photo) {
        if (points == null || width <= 0 || height <= 0 || viewWidth <= 0 || viewHeight <= 0) return null;
        boolean sideways = rotation == 90 || rotation == 270;
        int w = sideways ? height : width;
        int h = sideways ? width : height;
        float sx = (float) viewWidth / w;
        float sy = (float) viewHeight / h;
        float scale = photo ? Math.min(sx, sy) : Math.max(sx, sy);
        float left = (viewWidth - scale * w) / 2;
        float top = (viewHeight - scale * h) / 2;
        float[] projected = new float[points.length];
        for (int i = 0; i < points.length; i += 2) {
            float x = points[i], y = points[i + 1];
            float u = x, v = y;
            switch (rotation) {
                case 90: u = height - 1 - y; v = x; break;
                case 180: u = width - 1 - x; v = height - 1 - y; break;
                case 270: u = y; v = width - 1 - x; break;
            }
            projected[i] = left + (u + 0.5f) * scale;
            projected[i + 1] = top + (v + 0.5f) * scale;
        }
        return projected;
    }
}
