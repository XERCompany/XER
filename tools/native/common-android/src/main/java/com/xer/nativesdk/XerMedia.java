package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade over the XER FFmpeg bridge. */
public final class XerMedia {
    private XerMedia() {
    }

    private static Object result(String operation, JSONObject payload) throws XerNativeException {
        return XerNative.invokeResult("media", operation, payload);
    }

    public static String summary() throws XerNativeException {
        return String.valueOf(result("summary", XerNative.payload()));
    }

    public static JSONArray codecs() throws XerNativeException {
        return (JSONArray) result("codecs", XerNative.payload());
    }

    public static JSONArray inputFormats() throws XerNativeException {
        return (JSONArray) result("inputFormats", XerNative.payload());
    }

    public static JSONArray outputFormats() throws XerNativeException {
        return (JSONArray) result("outputFormats", XerNative.payload());
    }

    public static JSONArray filters() throws XerNativeException {
        return (JSONArray) result("filters", XerNative.payload());
    }

    public static JSONObject probe(String path) throws XerNativeException {
        return (JSONObject) result("probe", XerNative.payload("path", path));
    }

    public static JSONArray readPackets(String path, int maxPackets) throws XerNativeException {
        final JSONObject payload = XerNative.payload("path", path);
        XerNative.put(payload, "maxPackets", maxPackets);
        return (JSONArray) result("readPackets", payload);
    }

    public static JSONArray decodeVideo(String path, int streamIndex, int maxFrames, boolean includeData)
            throws XerNativeException {
        final JSONObject payload = XerNative.payload("path", path);
        XerNative.put(payload, "streamIndex", streamIndex);
        XerNative.put(payload, "maxFrames", maxFrames);
        XerNative.put(payload, "includeData", includeData);
        return (JSONArray) result("decodeVideo", payload);
    }

    public static JSONArray decodeAudio(String path, int streamIndex, int maxFrames, boolean includeData)
            throws XerNativeException {
        final JSONObject payload = XerNative.payload("path", path);
        XerNative.put(payload, "streamIndex", streamIndex);
        XerNative.put(payload, "maxFrames", maxFrames);
        XerNative.put(payload, "includeData", includeData);
        return (JSONArray) result("decodeAudio", payload);
    }

    public static void remux(String inputPath, String outputPath) throws XerNativeException {
        XerNative.invokeObject("media", "remux", io(inputPath, outputPath));
    }

    public static void transcode(String inputPath, String outputPath, String videoCodec,
                                 String audioCodec, int videoBitrate, int audioBitrate,
                                 int width, int height, int sampleRate, int channels)
            throws XerNativeException {
        final JSONObject payload = io(inputPath, outputPath);
        XerNative.put(payload, "videoCodec", videoCodec);
        XerNative.put(payload, "audioCodec", audioCodec);
        XerNative.put(payload, "videoBitrate", videoBitrate);
        XerNative.put(payload, "audioBitrate", audioBitrate);
        XerNative.put(payload, "width", width);
        XerNative.put(payload, "height", height);
        XerNative.put(payload, "sampleRate", sampleRate);
        XerNative.put(payload, "channels", channels);
        XerNative.invokeObject("media", "transcode", payload);
    }

    public static void filterGraph(String inputPath, String outputPath, String filterGraph)
            throws XerNativeException {
        final JSONObject payload = io(inputPath, outputPath);
        XerNative.put(payload, "filterGraph", filterGraph);
        XerNative.invokeObject("media", "filterGraph", payload);
    }

    public static void extractStream(String inputPath, int streamIndex, String outputPath)
            throws XerNativeException {
        final JSONObject payload = io(inputPath, outputPath);
        XerNative.put(payload, "streamIndex", streamIndex);
        XerNative.invokeObject("media", "extractStream", payload);
    }

    public static void imageToJpeg(String inputPath, String outputPath, int maxSize)
            throws XerNativeException {
        final JSONObject payload = io(inputPath, outputPath);
        XerNative.put(payload, "maxSize", maxSize);
        XerNative.invokeObject("media", "imageToJpeg", payload);
    }

    private static JSONObject io(String inputPath, String outputPath) {
        final JSONObject payload = XerNative.payload("inputPath", inputPath);
        XerNative.put(payload, "outputPath", outputPath);
        return payload;
    }
}
