package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade for the V8 JavaScript runtime embedded through XER JNI. */
public final class XerV8 {
    private XerV8() {
    }

    public static JSONObject available() throws XerNativeException {
        return XerNative.invokeObject("v8", "available", XerNative.payload());
    }

    public static Object eval(String source) throws XerNativeException {
        return XerNative.invokeResult("v8", "eval", XerNative.payload("source", source));
    }

    public static JSONArray loadScript(String name, String source) throws XerNativeException {
        final JSONObject payload = XerNative.payload("name", name);
        XerNative.put(payload, "source", source);
        return (JSONArray) XerNative.invokeResult("v8", "loadScript", payload);
    }

    public static JSONArray loadScriptFile(String path) throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("v8", "loadScript", XerNative.payload("path", path));
    }

    public static JSONArray listEffects() throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("v8", "listEffects", XerNative.payload());
    }

    public static JSONObject effectMeta(String id) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("v8", "effectMeta", XerNative.payload("id", id));
    }

    public static JSONObject renderEffect(String id, String inputPath, String outputPath,
                                          JSONObject parameters) throws XerNativeException {
        final JSONObject payload = XerNative.payload("id", id);
        XerNative.put(payload, "inputPath", inputPath);
        XerNative.put(payload, "outputPath", outputPath);
        if (parameters != null) XerNative.put(payload, "parameters", parameters);
        return XerNative.invokeObject("v8", "renderEffect", payload);
    }
}
