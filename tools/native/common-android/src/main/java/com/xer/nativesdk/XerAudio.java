package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java audio facade backed by the existing XER Android audio implementation. */
public final class XerAudio {
    private XerAudio() {
    }

    private static JSONObject inOut(String inputPath, String outputPath) {
        final JSONObject payload = XerNative.payload("inputPath", inputPath);
        XerNative.put(payload, "outputPath", outputPath);
        return payload;
    }

    public static String probe(String path) throws XerNativeException {
        return String.valueOf(XerNative.invokeResult("audio", "probe", XerNative.payload("path", path)));
    }

    public static void convert(String inputPath, String outputPath) throws XerNativeException {
        XerNative.invokeObject("audio", "convert", inOut(inputPath, outputPath));
    }

    public static void applyFx(String inputPath, String outputPath, String chainSpec)
            throws XerNativeException {
        final JSONObject payload = inOut(inputPath, outputPath);
        XerNative.put(payload, "chainSpec", chainSpec);
        XerNative.invokeObject("audio", "applyFx", payload);
    }

    public static JSONArray supportedEffects() throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("audio", "supportedEffects", XerNative.payload());
    }

    public static void spatialRender(String inputPath, String outputPath, float azimuth,
                                     float elevation, float distance, String mode)
            throws XerNativeException {
        final JSONObject payload = inOut(inputPath, outputPath);
        XerNative.put(payload, "azimuth", azimuth);
        XerNative.put(payload, "elevation", elevation);
        XerNative.put(payload, "distance", distance);
        XerNative.put(payload, "mode", mode);
        XerNative.invokeObject("audio", "spatialRender", payload);
    }

    public static void voiceTransform(String inputPath, String outputPath, String preset)
            throws XerNativeException {
        final JSONObject payload = inOut(inputPath, outputPath);
        XerNative.put(payload, "preset", preset);
        XerNative.invokeObject("audio", "voiceTransform", payload);
    }

    public static void playerLoad(String path) throws XerNativeException {
        XerNative.invokeObject("audio", "playerLoad", XerNative.payload("path", path));
    }

    public static void playerStart() throws XerNativeException {
        XerNative.invokeObject("audio", "playerStart", XerNative.payload());
    }

    public static void playerStop() throws XerNativeException {
        XerNative.invokeObject("audio", "playerStop", XerNative.payload());
    }

    public static boolean playerPause() throws XerNativeException {
        return Boolean.TRUE.equals(XerNative.invokeResult("audio", "playerPause", XerNative.payload()));
    }

    public static void playerResume() throws XerNativeException {
        XerNative.invokeObject("audio", "playerResume", XerNative.payload());
    }

    public static boolean playerSeek(double seconds) throws XerNativeException {
        return Boolean.TRUE.equals(XerNative.invokeResult(
                "audio", "playerSeek", XerNative.payload("seconds", seconds)));
    }

    public static boolean playerIsPlaying() throws XerNativeException {
        return Boolean.TRUE.equals(XerNative.invokeResult("audio", "playerIsPlaying", XerNative.payload()));
    }

    public static boolean playerIsLoaded() throws XerNativeException {
        return Boolean.TRUE.equals(XerNative.invokeResult("audio", "playerIsLoaded", XerNative.payload()));
    }

    public static double playerPosition() throws XerNativeException {
        return ((Number) XerNative.invokeResult("audio", "playerPosition", XerNative.payload())).doubleValue();
    }

    public static double playerDuration() throws XerNativeException {
        return ((Number) XerNative.invokeResult("audio", "playerDuration", XerNative.payload())).doubleValue();
    }

    public static String playerDescribe() throws XerNativeException {
        return String.valueOf(XerNative.invokeResult("audio", "playerDescribe", XerNative.payload()));
    }

    public static void playerSetVolume(float volume) throws XerNativeException {
        XerNative.invokeObject("audio", "playerSetVolume", XerNative.payload("volume", volume));
    }

    public static void playerSetLooping(boolean looping) throws XerNativeException {
        XerNative.invokeObject("audio", "playerSetLooping", XerNative.payload("looping", looping));
    }

    public static boolean playerSetEffectEnabled(String effect, boolean enabled) throws XerNativeException {
        final JSONObject payload = XerNative.payload("effect", effect);
        XerNative.put(payload, "enabled", enabled);
        return Boolean.TRUE.equals(XerNative.invokeResult("audio", "playerSetEffectEnabled", payload));
    }

    public static boolean playerSetEffectParameter(String effect, String parameter, float value)
            throws XerNativeException {
        final JSONObject payload = XerNative.payload("effect", effect);
        XerNative.put(payload, "parameter", parameter);
        XerNative.put(payload, "value", value);
        return Boolean.TRUE.equals(XerNative.invokeResult("audio", "playerSetEffectParameter", payload));
    }
    public static JSONArray customPresets() throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("audio", "customPresets", XerNative.payload());
    }

    public static JSONArray customAlgorithms() throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("audio", "customAlgorithms", XerNative.payload());
    }

    public static JSONObject renderCustomPreset(String inputPath, String outputPath, String preset)
            throws XerNativeException {
        final JSONObject payload = inOut(inputPath, outputPath);
        XerNative.put(payload, "preset", preset);
        return XerNative.invokeObject("audio", "renderCustomPreset", payload);
    }

    public static JSONArray synthEngines() throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("audio", "synthEngines", XerNative.payload());
    }

    public static JSONObject synthRender(String outputPath, String engine, int note,
                                         double duration, double velocity) throws XerNativeException {
        final JSONObject payload = XerNative.payload("outputPath", outputPath);
        XerNative.put(payload, "engine", engine);
        XerNative.put(payload, "note", note);
        XerNative.put(payload, "duration", duration);
        XerNative.put(payload, "velocity", velocity);
        return XerNative.invokeObject("audio", "synthRender", payload);
    }

    public static JSONObject midiRender(String outputPath, org.json.JSONArray notes, double sampleRate)
            throws XerNativeException {
        final JSONObject payload = XerNative.payload("outputPath", outputPath);
        if (notes != null) XerNative.put(payload, "notes", notes);
        XerNative.put(payload, "sampleRate", sampleRate);
        return XerNative.invokeObject("audio", "midiRender", payload);
    }

    public static JSONObject midiParse(String path) throws XerNativeException {
        return XerNative.invokeObject("audio", "midiParse", XerNative.payload("path", path));
    }

}
