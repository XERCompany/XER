package com.xer.nativesdk;

import org.json.JSONObject;

/** Java facade over XER::Helper::FileDiff. */
public final class XerDiff {
    private XerDiff() {
    }

    public static JSONObject text(String before, String after) throws XerNativeException {
        final JSONObject payload = XerNative.payload("before", before);
        XerNative.put(payload, "after", after);
        return (JSONObject) XerNative.invokeResult("diff", "text", payload);
    }
}
