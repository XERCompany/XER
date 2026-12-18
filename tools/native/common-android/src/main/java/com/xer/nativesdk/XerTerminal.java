package com.xer.nativesdk;

import org.json.JSONObject;

/** Java facade over the buffered XER terminal output API. */
public final class XerTerminal {
    private XerTerminal() {
    }

    public static void write(String text) throws XerNativeException {
        invoke("write", text, false);
    }

    public static void writeError(String text) throws XerNativeException {
        invoke("write", text, true);
    }

    public static void writeLine(String text) throws XerNativeException {
        invoke("writeLine", text, false);
    }

    public static void writeErrorLine(String text) throws XerNativeException {
        invoke("writeLine", text, true);
    }

    public static void flush(boolean stderr) throws XerNativeException {
        invoke("flush", "", stderr);
    }

    public static void reset() throws XerNativeException {
        XerNative.invokeObject("terminal", "reset", XerNative.payload());
    }

    public static String snapshot(boolean stderr) throws XerNativeException {
        return String.valueOf(XerNative.invokeResult("terminal", "snapshot", streamPayload(stderr)));
    }

    public static String snapshotPlainText(boolean stderr) throws XerNativeException {
        return String.valueOf(XerNative.invokeResult("terminal", "snapshotPlainText", streamPayload(stderr)));
    }

    private static void invoke(String operation, String text, boolean stderr) throws XerNativeException {
        final JSONObject payload = streamPayload(stderr);
        if (!text.isEmpty()) XerNative.put(payload, "text", text);
        XerNative.invokeObject("terminal", operation, payload);
    }

    private static JSONObject streamPayload(boolean stderr) {
        return XerNative.payload("stream", stderr ? "stderr" : "stdout");
    }
}
