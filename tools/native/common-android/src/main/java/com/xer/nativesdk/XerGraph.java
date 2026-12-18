package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade over the complete XER NodeGraph registry/executor. */
public final class XerGraph {
    private XerGraph() {
    }

    public static JSONArray catalog() throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("graph", "catalog", XerNative.payload());
    }

    public static JSONArray validate(JSONObject graph) throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("graph", "validate", XerNative.payload("graph", graph));
    }

    public static JSONObject serialize(JSONObject graph) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("graph", "serialize", XerNative.payload("graph", graph));
    }

    public static JSONObject run(JSONObject graph, JSONObject inputs) throws XerNativeException {
        final JSONObject payload = XerNative.payload("graph", graph);
        if (inputs != null) XerNative.put(payload, "inputs", inputs);
        return (JSONObject) XerNative.invokeResult("graph", "run", payload);
    }

    public static JSONObject run(JSONObject graph) throws XerNativeException {
        return run(graph, null);
    }
}
